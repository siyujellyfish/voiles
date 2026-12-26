/* 邊上的名稱屬於匯入者。宣告範圍只含這份來源本身，不轉出相依模組。 */
typedef struct {
    const char *path, *data, *body;
    size_t parent, child, order;
    int finished;
    Names qualifiers, aliases, symbols, owners, alias_sites;
    size_t functions_begin, functions_end, ints_begin, ints_end, texts_begin, texts_end;
} SeedModule;
static SeedModule *modules, *active_module;
static Names module_names;

static SeedModule *module_for(Span n) {
    size_t id=first_name_index(&module_names,n);
    return id==SIZE_MAX ? NULL : &modules[id];
}
static int is_qualifier(Span n) {
    if(!n.n) return 0;
    return active_module ? contains(&active_module->qualifiers,n) : same(n,qualified_module);
}
static int local_shared_int(Span n) {
    size_t i=first_name_index(&shared_ints,n);
    return i!=SIZE_MAX && (!active_module ? !reading_imported_entry : i>=active_module->ints_begin);
}
static size_t exported_index(Span owner,const Names *table,Span member) {
    SeedModule *m=module_for(owner);
    if(!m || !m->finished) return SIZE_MAX;
    size_t i=first_name_index(table,member);
    if(table==&functions) return i>=m->functions_begin && i<m->functions_end ? i : SIZE_MAX;
    if(table==&shared_ints) return i>=m->ints_begin && i<m->ints_end ? i : SIZE_MAX;
    return i>=m->texts_begin && i<m->texts_end ? i : SIZE_MAX;
}

static int import_name_taken(Span n) {
    size_t index=first_name_index(&imported_aliases,n);
    if(public_cli && active_module && index<active_module->alias_sites.count) {
        cursor=active_module->alias_sites.items[index].p;
        error("靜態錯誤: 匯入名稱已宣告");
    }
    return is_qualifier(n) || index!=SIZE_MAX;
}
static int alias_exports(size_t i,const Names *table) {
    return !active_module || exported_index(active_module->owners.items[i],table,imported_symbols.items[i])!=SIZE_MAX;
}
static Span imported_function(size_t i) {
    if(!alias_exports(i,&functions)) error("匯入名稱不是函式");
    return imported_symbols.items[i];
}
static int imported_int_filter(size_t index,void *context) {
    (void)context;
    return alias_exports(index,&shared_ints) && contains(&shared_ints,imported_symbols.items[index]);
}
static size_t imported_int_index(Span n) {
    return first_name_filtered(&imported_aliases,n,imported_aliases.count,imported_int_filter,NULL);
}
