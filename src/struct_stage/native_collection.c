/* Container values are owned. A checked selection retains the selected value. */
typedef struct Node Node;
typedef struct { const char *name; Node *value; int64_t index; Text *key; } Item;
struct Node { size_t refs, size, capacity; Text *text; unsigned tag; int64_t number; Item *items; };
enum { MISSING, INTEGER, BOOLEAN, STRING, DECIMAL, LIST, RECORD, DICT };
static Node *node(unsigned tag, int64_t n, const char *site) {
    Node *v=calloc(1,sizeof *v);
    if (!v) fail(site,"運算失敗");
    v->refs=1; v->tag=tag; v->number=n;
    return v;
}
static Node *keep(Node *v) { if (v) ++v->refs; return v; }
static Node *move_node(Node **slot) { Node *v=*slot; *slot=NULL; return v; }
static void drop_node(Node **slot) {
    Node *v=move_node(slot);
    if (!v || --v->refs) return;
    for (size_t i=0;i<v->size;i++) { release(&v->items[i].key); drop_node(&v->items[i].value); }
    release(&v->text); free(v->items); free(v);
}
#define AUTO_NODE __attribute__((cleanup(drop_node))) Node *
static void put_node(Node **slot,Node *v) { drop_node(slot); *slot=v; }
static int64_t add_item(Node *v,const char *name,Node *item,const char *site) {
    if (!v || (v->tag!=LIST && v->tag!=RECORD && v->tag!=DICT)) fail(site,"運算失敗");
    if (v->size==v->capacity) {
        if (v->capacity>SIZE_MAX/sizeof(Item)/2) fail(site,"運算失敗");
        v->capacity=v->capacity ? 2*v->capacity : 4;
        v->items=resize(v->items,v->capacity*sizeof(Item),site);
    }
    v->items[v->size++]=(Item){name,item};
    return (int64_t)v->size;
}
static Node *text_node(Text *s, const char *site) {
    Node *v = node(STRING,0,site);
    v->text = s;
    return v;
}
static int64_t scalar(Node *v,const char *site) {
    if (!v || (v->tag!=INTEGER && v->tag!=BOOLEAN && v->tag!=DECIMAL)) return raise_fault(site,EVALUATION);
    return v->number;
}
static Item *find_key(Node *v,int64_t index,Text *key) {
    for (size_t i=0;i<v->size;i++) {
        Item *entry=&v->items[i];
        if (key && entry->key && key->size==entry->key->size &&
            !memcmp(key->data,entry->key->data,key->size)) return entry;
        if (!key && !entry->key && entry->index==index) return entry;
    }
    return NULL;
}
static int64_t set_key(Node *dict,int64_t index,Text *key,Node *value,const char *site) {
    if (!dict || dict->tag!=DICT) fail(site,"運算失敗");
    Item *entry=find_key(dict,index,key);
    if (entry) { put_node(&entry->value,value); release(&key); }
    else {
        add_item(dict,NULL,value,site);
        entry=&dict->items[dict->size-1];
        entry->index=index; entry->key=key;
    }
    return dict->size;
}
static Node *select_key(Node *v,int64_t index,Text *key,const char *site) {
    Item *entry=v && v->tag==DICT ? find_key(v,index,key) : NULL;
    if (!entry) { raise_fault(site,EVALUATION); return NULL; }
    return keep(entry->value);
}
static Node *select_index(Node *v,int64_t i,const char *site) {
    if (v && v->tag==DICT) return select_key(v,i,NULL,site);
    if (!v || v->tag!=LIST || i<0 || (uint64_t)i>=v->size) { raise_fault(site,EVALUATION); return NULL; }
    return keep(v->items[i].value);
}
static Item *record_field(Node *v, const char *name) {
    if (v && v->tag == RECORD)
        for (size_t i=0; i<v->size; ++i)
            if (!strcmp(v->items[i].name,name)) return &v->items[i];
    return NULL;
}
static int64_t field_number(Node *v,const char *name,const char *site) {
    Item *field=record_field(v,name);
    return field ? scalar(field->value,site) : raise_fault(site,EVALUATION);
}
static int64_t field_byte(Node *v,const char *name,int64_t i,int64_t j,const char *site) {
    Item *field=record_field(v,name);
    return field && field->value->tag==STRING ? byte_at(field->value->text,i,j,site) : raise_fault(site,EVALUATION);
}
static void write_field(Node *v,const char *name,Node *value,const char *site) {
    Item *field=record_field(v,name);
    if (field) put_node(&field->value,value);
    else add_item(v,name,value,site);
}
static Node *copy_record(Node *v,const char *site) {
    Node *copy=node(RECORD,0,site);
    for (size_t i=0; i<v->size; ++i)
        add_item(copy,v->items[i].name,keep(v->items[i].value),site);
    return copy;
}
static int64_t pop_number(Node *v,const char *site) {
    if (!v || v->tag!=LIST || !v->size) return raise_fault(site,EVALUATION);
    Node **slot=&v->items[--v->size].value;
    int64_t n=scalar(*slot,site);
    drop_node(slot); return n;
}
static Node *read_byte_list(Text *path,const char *site) {
    if (memchr(path->data,0,path->size)) fail(site,"運算失敗");
    FILE *f=fopen((const char *)path->data,"rb");
    if (!f) fail(site,"運算失敗");
    Node *v=node(LIST,0,site);
    unsigned char bytes[8192]; size_t n;
    while ((n=fread(bytes,1,sizeof bytes,f))>0)
        for (size_t i=0;i<n;i++) add_item(v,NULL,node(INTEGER,bytes[i],site),site);
    if (ferror(f)) fail(site,"運算失敗");
    fclose(f); return v;
}
