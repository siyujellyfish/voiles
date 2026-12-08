#include <signal.h>
#include <inttypes.h>
#include <string.h>

typedef struct {
    size_t refs, size, count;
    size_t *starts;
    unsigned char data[];
} Text;

static int arg_count;
static char **arg_values;

static void release(Text **slot) {
    Text *s = *slot;
    if (s && --s->refs == 0) {
        free(s->starts);
        free(s);
    }
    *slot = NULL;
}
static Text *retain(Text *s) { if (s) ++s->refs; return s; }
static Text *take(Text **slot) { Text *s = *slot; *slot = NULL; return s; }
static void store(Text **slot, Text *s) { release(slot); *slot = s; }
#define AUTO_TEXT __attribute__((cleanup(release))) Text *

static void *resize(void *p, size_t n, const char *site) {
    void *out = realloc(p, n);
    if (!out) fail(site, "運算失敗");
    return out;
}
static Text *text(const void *data, size_t size, const char *site) {
    if (size > SIZE_MAX - sizeof(Text) - 1) fail(site, "運算失敗");
    Text *s = resize(NULL, sizeof(Text) + size + 1, site);
    s->refs = 1; s->size = size; s->starts = NULL; s->count = 0;
    if (size) memcpy(s->data, data, size);
    s->data[size] = 0;
    return s;
}
static unsigned property(const Range *rows, size_t count, uint32_t cp) {
    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi-lo)/2;
        if (rows[mid].last < cp) lo = mid+1;
        else hi = mid;
    }
    return lo < count && rows[lo].first <= cp ? rows[lo].prop : Other;
}
#define PROP(table, cp) property(table, sizeof(table)/sizeof(table[0]), cp)

static uint32_t decode(const unsigned char *s, size_t n, size_t *index, const char *site) {
    unsigned c = s[(*index)++];
    if (c < 128) return c;
    unsigned extra = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
    if (c < 0xc2 || c > 0xf4 || extra > n - *index) fail(site, "運算失敗");
    uint32_t cp = c & (0x7f >> (extra+1));
    for (unsigned j=0; j<extra; ++j) {
        unsigned next = s[(*index)++];
        if ((next & 0xc0) != 0x80) fail(site, "運算失敗");
        cp = (cp << 6) | (next & 63);
    }
    if ((extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) ||
        (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff) fail(site, "運算失敗");
    return cp;
}

static void boundaries(Text *s, const char *site) {
    if (s->starts) return;
    size_t capacity = 16;
    s->starts = resize(NULL, capacity*sizeof(size_t), site);
    unsigned prev = Start;
    int ri = 0, emoji = 0, zwj = 0, base = 0, linked = 0;
    for (size_t i=0; i<s->size;) {
        size_t start = i;
        uint32_t cp = decode(s->data, s->size, &i, site);
        unsigned next = cp >= 0xac00 && cp <= 0xd7a3 ?
            ((cp-0xac00)%28 == 0 ? LV : LVT) : PROP(GCB,cp);
        int pict = PROP(EP,cp) == Extended_Pictographic;
        unsigned indic = PROP(INCB,cp);
        int join = prev == CR && next == LF;
        if (!(prev == Start || prev == Control || prev == CR || prev == LF ||
              next == Control || next == CR || next == LF)) {
            join = (prev == L && (next == L || next == V || next == LV || next == LVT)) ||
                ((prev == LV || prev == V) && (next == V || next == T)) ||
                ((prev == LVT || prev == T) && next == T) || next == Extend || next == ZWJ ||
                next == SpacingMark || prev == Prepend || (linked && indic == Consonant) ||
                (zwj && pict) || (ri && next == Regional_Indicator);
        }
        if (!join) {
            if (s->count == capacity-1) {
                if (capacity > SIZE_MAX / sizeof(size_t) / 2) fail(site, "運算失敗");
                capacity *= 2;
                s->starts = resize(s->starts, capacity*sizeof(size_t), site);
            }
            s->starts[s->count++] = start;
        }
        ri = next == Regional_Indicator && !ri;
        zwj = next == ZWJ && emoji;
        emoji = pict || (emoji && next == Extend);
        if (indic == Consonant) { base = 1; linked = 0; }
        else if (indic == Linker) linked = base;
        else if (indic != Extend) { base = 0; linked = 0; }
        prev = next;
    }
    s->starts[s->count] = s->size;
}

static int64_t length(Text *s, const char *site) { boundaries(s,site); return s->count; }
static int64_t parse_int(Text *s, const char *site) {
    size_t i = 0;
    int negative = s->size && s->data[0] == '-';
    if (negative || (s->size && s->data[0] == '+')) ++i;
    if (i == s->size) return raise_fault(site, CONVERSION);
    uint64_t magnitude = 0, limit = (uint64_t)INT64_MAX + negative;
    for (; i < s->size; ++i) {
        unsigned digit = (unsigned)s->data[i] - '0';
        if (digit > 9 || magnitude > (limit - digit) / 10)
            return raise_fault(site, CONVERSION);
        magnitude = magnitude * 10 + digit;
    }
    if (!negative) return (int64_t)magnitude;
    return magnitude == limit ? INT64_MIN : -(int64_t)magnitude;
}
static size_t offset(int64_t index, size_t n, const char *site) {
    uint64_t distance = 0 - (uint64_t)index;
    if (index < 0 && distance <= n) return n-distance;
    if (index >= 0 && (uint64_t)index < n) return index;
    return raise_fault(site, EVALUATION);
}
static Text *grapheme(Text *s, int64_t i, const char *site) {
    boundaries(s,site);
    size_t k=offset(i,s->count,site);
    if (fault_site) return NULL;
    size_t start=s->starts[k];
    return text(s->data+start,s->starts[k+1]-start,site);
}
static int64_t byte_at(Text *s, int64_t i, int64_t j, const char *site) {
    boundaries(s,site);
    size_t k = offset(i,s->count,site);
    if (fault_site) return 0;
    size_t start = s->starts[k], n = offset(j,s->starts[k+1]-start,site);
    return fault_site ? 0 : s->data[start+n];
}
static Text *replace_text(Text **owner, int64_t index, Text *rhs, const char *site) {
    Text *old = *owner;
    boundaries(old,site);
    boundaries(rhs,site);
    size_t k = offset(index,old->count,site);
    if (fault_site || rhs->count != 1) {
        raise_fault(site,EVALUATION);
        return NULL;
    }
    size_t start = old->starts[k], end = old->starts[k+1];
    size_t kept = old->size - (end-start);
    if (rhs->size > SIZE_MAX-kept) fail(site,"運算失敗");
    size_t size = kept + rhs->size;
    Text *next = text(NULL,0,site);
    if (size > SIZE_MAX-sizeof(Text)-1) fail(site,"運算失敗");
    next = resize(next,sizeof(Text)+size+1,site);
    next->size = size;
    memcpy(next->data,old->data,start);
    memcpy(next->data+start,rhs->data,rhs->size);
    memcpy(next->data+start+rhs->size,old->data+end,old->size-end);
    next->data[size] = 0;
    Text *result = retain(rhs);
    store(owner,next);
    return result;
}
static Text *argument(int64_t i, const char *site) {
    if (i<0 || i>=arg_count) fail(site,"運算失敗");
    Text *s = text(arg_values[i],strlen(arg_values[i]),site);
    boundaries(s,site);
    return s;
}
static Text *read_text(Text *path, const char *site) {
    if (memchr(path->data,0,path->size)) fail(site,"運算失敗");
    FILE *f = fopen((const char*)path->data,"rb");
    if (!f) fail(site,"運算失敗");
    size_t size=0, capacity=8192;
    unsigned char *bytes=resize(NULL,capacity,site);
    for (;;) {
        size += fread(bytes+size,1,capacity-size,f);
        if (ferror(f)) fail(site,"運算失敗");
        if (feof(f)) break;
        if (capacity > SIZE_MAX/2) fail(site,"運算失敗");
        capacity *= 2;
        bytes=resize(bytes,capacity,site);
    }
    fclose(f);
    Text *s=text(bytes,size,site);
    free(bytes);
    boundaries(s,site);
    return s;
}
static int64_t print_text(FILE *out, Text *s,const char *site) {
    if (fwrite(s->data,1,s->size,out)!=s->size || fflush(out)!=0) fail(site,"運算失敗");
    return 0;
}
typedef struct { char *buf; size_t size, capacity; } Builder;
static void drop_builder(Builder *b) { free(b->buf); }
static void append(Builder *b,const void *src,size_t n,const char *site) {
    if (n > SIZE_MAX-b->size) fail(site,"運算失敗");
    size_t need=b->size+n;
    if (need>b->capacity) {
        b->capacity = need > SIZE_MAX/2 ? need : need*2;
        b->buf=resize(b->buf,b->capacity,site);
    }
    if (n) memcpy(b->buf+b->size,src,n);
    b->size=need;
}
static void format_int(Builder *b,int64_t value,int hex,const char *site) {
    char buf[32];
    int n=hex ? snprintf(buf,sizeof buf,"%" PRIx64,(uint64_t)value)
              : snprintf(buf,sizeof buf,"%" PRId64,value);
    append(b,buf,(size_t)n,site);
}
static Text *finish(Builder *b,const char *site) {
    Text *s=text(b->buf,b->size,site);
    return s;
}

/* places == -1 selects the shortest plain decimal form. */
static void format_decimal(Builder *builder,int64_t value,int places,const char *site) {
    if (value==DEC_NAN) { append(builder,"NaN",3,site); return; }
    if (value<0) append(builder,"-",1,site);
    if (decimal_infinite(value)) { append(builder,"Infinity",8,site); return; }
    int64_t mag=decimal_zero(value) ? 0 : value<0 ? -value : value;
    uint64_t coeff=mag%DEC_RADIX;
    int exp=mag ? (int)(mag/DEC_RADIX)-398 : 0;
    if (places>=0 && exp < -places) {
        coeff=(uint64_t)half_even(coeff,-places-exp,0);
        exp=-places;
    }
    if (places<0) {
        while (coeff && coeff%10==0) { coeff/=10; ++exp; }
        places=exp<0 ? -exp : 0;
    }
    char digits[32];
    int len=snprintf(digits,sizeof digits,"%" PRIu64,coeff);
    int point=len+exp;
    if (point<=0) append(builder,"0",1,site);
    for (int i=0;i<point;++i) append(builder,i<len ? digits+i : "0",1,site);
    if (places) append(builder,".",1,site);
    for (int i=0;i<places;++i) {
        int k=point+i;
        append(builder,k>=0 && k<len ? digits+k : "0",1,site);
    }
}
