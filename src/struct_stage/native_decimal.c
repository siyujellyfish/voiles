/* The checked plan encodes coefficient and quantum in an int64_t slot.
   Keep one rounding point per operation, including subnormal results. */
typedef unsigned __int128 DecimalMagnitude;
typedef __int128 DecimalSigned;
#define DEC_RADIX INT64_C(10000000000000000)
#define DEC_NAN INT64_MAX
#define DEC_INF (INT64_MAX-1)
#define DEC_NEG_ZERO INT64_MIN

static int decimal_zero(int64_t v) { return v==0 || v==DEC_NEG_ZERO; }
static int decimal_infinite(int64_t v) { return v==DEC_INF || v==-DEC_INF; }
static inline int decimal_unequal(int64_t a,int64_t b) {
    return a==DEC_NAN || b==DEC_NAN || (a!=b && !(decimal_zero(a) && decimal_zero(b)));
}
static int64_t decimal_negate(int64_t v) {
    if (v==DEC_NAN) return v;
    if (decimal_zero(v)) return v==0 ? DEC_NEG_ZERO : 0;
    return -v;
}
static DecimalMagnitude power10(unsigned n) {
    DecimalMagnitude result=1;
    while (n--) result*=10;
    return result;
}
static int decimal_digits(DecimalMagnitude magnitude) {
    int digits=1;
    while (magnitude>=10) { magnitude/=10; ++digits; }
    return digits;
}
static DecimalMagnitude half_even(DecimalMagnitude n, int discard, int sticky) {
    if (discard>38) return 0;
    DecimalMagnitude scale=power10(discard), kept=n/scale, twice=(n%scale)*2;
    return kept+(twice>scale || (twice==scale && ((kept&1) || sticky)));
}
static int64_t decimal_round(DecimalMagnitude n,int exp,int sticky,int negative,const char *site) {
    int discard=decimal_digits(n)-16;
    if (discard<0) discard=0;
    if (discard < -398-exp) discard=-398-exp;
    int64_t coeff=(int64_t)half_even(n,discard,sticky);
    exp+=discard;
    if (!coeff) return negative ? DEC_NEG_ZERO : 0;
    if (coeff==DEC_RADIX) { coeff/=10; ++exp; }
    while (coeff<DEC_RADIX/10 && exp> -398) { coeff*=10; --exp; }
    if (exp>369) return raise_fault(site,EVALUATION);
    int64_t encoded=(int64_t)(exp+398)*DEC_RADIX+coeff;
    return negative ? -encoded : encoded;
}
static inline int64_t decimal_math(int64_t a,char op,int64_t b,const char *site) {
    if (op=='~') return decimal_negate(b);
    if (a==DEC_NAN || b==DEC_NAN) return DEC_NAN;
    if (op=='-') { b=decimal_negate(b); op='+'; }
    int negative=(a<0)!=(b<0);
    if (decimal_infinite(a) || decimal_infinite(b)) {
        if (op=='+') {
            if (decimal_infinite(a) && decimal_infinite(b) && a!=b) return DEC_NAN;
            return decimal_infinite(a) ? a : b;
        }
        if (op=='*' && (decimal_zero(a) || decimal_zero(b))) return DEC_NAN;
        if (op=='/' && decimal_infinite(b)) {
            if (decimal_infinite(a)) return DEC_NAN;
            return negative ? DEC_NEG_ZERO : 0;
        }
        return negative ? -DEC_INF : DEC_INF;
    }
    if (op=='+') {
        if (decimal_zero(a) && decimal_zero(b)) return a<0 && b<0 ? DEC_NEG_ZERO : 0;
        if (decimal_zero(a)) return b;
        if (decimal_zero(b)) return a;
    } else {
        if (op=='/' && decimal_zero(b)) return raise_fault(site,EVALUATION);
        if (decimal_zero(a) || decimal_zero(b)) return negative ? DEC_NEG_ZERO : 0;
    }
    int64_t ma=a<0 ? -a : a, mb=b<0 ? -b : b;
    int ea=(int)(ma/DEC_RADIX)-398, eb=(int)(mb/DEC_RADIX)-398;
    DecimalMagnitude ca=ma%DEC_RADIX, cb=mb%DEC_RADIX;
    if (op=='*') return decimal_round(ca*cb,ea+eb,0,negative,site);
    if (op=='/') {
        int digits=17+decimal_digits(cb)-decimal_digits(ca);
        DecimalMagnitude numerator=ca*power10(digits);
        return decimal_round(numerator/cb,ea-eb-digits,numerator%cb!=0,negative,site);
    }
    if (ea-eb>17) return a;
    if (eb-ea>17) return b;
    int exp=ea<eb ? ea : eb;
    DecimalSigned x=(DecimalSigned)(ca*power10(ea-exp)), y=(DecimalSigned)(cb*power10(eb-exp));
    DecimalSigned sum=(a<0 ? -x : x)+(b<0 ? -y : y);
    return decimal_round(sum<0 ? -sum : sum,exp,0,sum<0,site);
}
