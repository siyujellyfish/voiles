/* 單檔各輪共用相同的來源與括號規則。進出區塊只改表長，不保留會因擴容失效的指標。 */
extern int64_t voiles_single_file_entry(SeedMachine *);
enum SingleStatement { S_EMPTY, S_STATEMENT, S_RETURN, S_ARM, S_ELSE };
typedef struct {
    size_t base;
    enum SingleStatement last;
    Names entry, joined;
    int exited, has_exit;
} SingleScope;
typedef struct {
    SingleSymbols symbols;
    SingleScope scopes[192];
    size_t depth;
    const char *start, *conflict, *collision, *bad_main;
    size_t target;
    int immutable, initialized;
    Span name;
    int type, duplicate_function, resume;
} SingleFile;

static void single_add(SingleTable *table,Span name,int type,int immutable) {
    size_t i=table->names.count;
    table->bindings=seed_reserve(table->bindings,&table->capacity,i,sizeof *table->bindings);
    table->bindings[i]=(SingleBinding){type,immutable};
    append(&table->names,name);
}

/* 只合併可達出口的外層宣告。區塊結束後還原入口，再讀下一個條件。 */
static void single_leave(SingleSymbols *s,SingleScope *scope,SingleScope *parent) {
    if(parent->last==S_ARM || parent->last==S_ELSE) {
        if(!s->exited) {
            Names remaining={0};
            LocalQuery q={.kind=LEAVE_SCOPE,.input=&scope->entry,.lookup=&s->pending,.output=&remaining};
            if(local_rule(q)) abort();
            join_pending(&parent->joined,&remaining,0,0);
            parent->has_exit=1;
            free(remaining.items);
        }
    }
    free(s->pending.items);
    s->pending=scope->entry;
    s->exited=scope->exited;
}

static void single_file_error(SingleFile *f,const char *key) {
    if(!strcmp(key,"collision")) { cursor=f->collision; error("重複頂層名稱"); }
    if(!strcmp(key,"signature")) {
        cursor=f->bad_main;
        error("靜態錯誤: 首版入口 fn main() 必須標註 -> int");
    }
    if(!strcmp(key,"flow")) { cursor=f->symbols.failure; error(f->symbols.reason); }
    if(!strcmp(key,"main")) {
        fprintf(stderr,"%s: 靜態錯誤: 首版單檔來源缺少合法的 fn main()\n",file);
        exit(1);
    }
    if(!strcmp(key,"conflict")) {
        cursor=f->conflict;
        error(f->duplicate_function ? "靜態錯誤: 首版函式名稱不能有歧義或重複無參數簽章" :
                                      "靜態錯誤: 頂層作用域重複宣告變數");
    }
    if(!strcmp(key,"duplicate")) { cursor=f->start; error("靜態錯誤: 同一作用域重複宣告變數"); }
    if(!strcmp(key,"target")) { cursor=f->name.p; error("靜態錯誤: 賦值目標尚未宣告"); }
    if(!strcmp(key,"last_return")) {
        ++cursor;
        scan_source_trivia_mode(1);
        single_syntax_site();
        error("語法錯誤: 函式最外層最後一條語句必須為明確 return");
    }
    single_syntax_site();
    if(!strcmp(key,"no_items")) error("語法錯誤: 來源檔案至少需要合法頂層宣告");
    if(!strcmp(key,"type")) error("語法錯誤: 首版僅接受明確的 int 或 bool 型別");
    if(!strcmp(key,"name")) error("語法錯誤: 缺少合法名稱");
    if(!strcmp(key,"parameters")) error("語法錯誤: 首版函式宣告必須包含空參數圓括號");
    if(!strcmp(key,"nonempty")) error("語法錯誤: 首版函式不得有參數");
    if(!strcmp(key,"arrow")) error("語法錯誤: 首版函式必須標註 -> int 或 -> bool");
    if(!strcmp(key,"condition")) error("語法錯誤: if 與 else if 條件須有完整圓括號");
    if(!strcmp(key,"open")) error("語法錯誤: 語句區塊必須使用左大括號");
    if(!strcmp(key,"empty")) error("語法錯誤: 語句區塊至少必須有一條語句");
    if(!strcmp(key,"const")) error("語法錯誤: const 宣告時必須立即初始化");
    if(!strcmp(key,"colon")) error("語法錯誤: 一般變數宣告必須標註型別");
    if(!strcmp(key,"assign")) error("語法錯誤: 首版具名語句必須為 var 賦值");
    if(!strcmp(key,"statement")) error("語法錯誤: 首版不接受的語句或未核准語法");
    if(!strcmp(key,"separator")) error("語法錯誤: 語句之間必須以換行分隔");
    if(!strcmp(key,"top")) error("語法錯誤: 首版頂層只接受 fn、const、var 宣告");
    if(!strcmp(key,"top_separator")) error("語法錯誤: 頂層宣告必須以換行分隔");
    abort();
}

static int64_t single_file_host(void *context,const char *op,const char *key);
static int single_pass(SingleFile *f,enum SinglePhase phase) {
    f->symbols.phase=phase;
    f->symbols.values.names.count=0;
    f->depth=0;
    f->resume=0;
    f->scopes[0]=(SingleScope){0};
    cursor=source;
    SeedMachine machine={.context=f,.host=single_file_host};
    return (int)run_source_unit(voiles_single_file_entry,machine,&f->resume,2);
}

static int64_t single_file_host(void *context,const char *op,const char *key) {
    SingleFile *f=context;
    SingleSymbols *s=&f->symbols;
    SingleScope *scope=&f->scopes[f->depth];
    if(!strcmp(op,"single_mode") && !strcmp(key,"file")) return s->phase==SINGLE_START;
    if(!strcmp(op,"single_error")) single_file_error(f,key);
    if(!strcmp(op,"single_take")) {
        /* else 可跨行。若未命中，必須讓外層看到原本的分隔位置。 */
        if(!strcmp(key,"else")) {
            const char *saved=cursor;
            if(take(key)) return 1;
            cursor=saved;
            return 0;
        }
        if(!strcmp(key,")")) space();
        else if(scan_source_trivia_mode(1)) return 0;
        return take(key);
    }
    if(!strcmp(op,"single_read")) {
        if(!strcmp(key,"start")) { space(); f->start=cursor; return *cursor!=0; }
        if(!strcmp(key,"no_items")) return !s->functions.names.count && !s->values.names.count;
        if(!strcmp(key,"conflict")) return f->conflict!=NULL;
        if(!strcmp(key,"collision")) return f->collision!=NULL;
        if(!strcmp(key,"main")) return contains(&s->functions.names,(Span){"main",4});
        if(!strcmp(key,"top")) return !f->depth;
        if(!strcmp(key,"function_body")) return f->depth==1;
        if(!strcmp(key,"arm")) return scope->last==S_ARM;
        if(!strcmp(key,"otherwise")) return scope->last==S_ELSE;
        if(!strcmp(key,"failed")) return s->failure!=NULL;
        if(!strcmp(key,"main_int")) return !f->bad_main;
        if(!strcmp(key,"entry")) return is(f->name,"main");
        if(!strcmp(key,"integer")) return f->type==1;
        if(!strcmp(key,"syntax")) return s->phase==SINGLE_SYNTAX;
        if(!strcmp(key,"names")) return s->phase==SINGLE_NAMES;
        if(!strcmp(key,"types")) return s->phase==SINGLE_TYPES;
        if(!strcmp(key,"reachable")) return s->phase==SINGLE_FLOW && !s->exited;
        if(!strcmp(key,"constant")) return s->values.bindings[f->target].immutable;
        if(!strcmp(key,"empty")) return scope->last==S_EMPTY;
        if(!strcmp(key,"returned")) return scope->last==S_RETURN;
        if(!strcmp(key,"end")) return !*cursor;
        if(!strcmp(key,"close")) return *cursor=='}';
        if(!strcmp(key,"newline")) return skip_source_trivia();
        if(!strcmp(key,"declaration")) return at("var") || at("const");
        if(!strcmp(key,"name")) {
            if(scan_source_trivia_mode(1) || !first(*cursor) || keyword(peek_word())) return 0;
            f->name=name();
            return 1;
        }
        if(!strcmp(key,"duplicate")) {
            size_t i=binding_index(&s->values.names,f->name,s->values.names.count,BY_NAME);
            return i!=SIZE_MAX && i>=scope->base;
        }
        if(!strcmp(key,"target")) {
            f->target=binding_index(&s->values.names,f->name,s->values.names.count,BY_NAME);
            if(f->target==SIZE_MAX) return 0;
            f->type=s->values.bindings[f->target].type;
            return 1;
        }
        abort();
    }
    if(strcmp(op,"single_push")) abort();
    if(!strcmp(key,"syntax")) return single_pass(f,SINGLE_SYNTAX);
    if(!strcmp(key,"names")) return single_pass(f,SINGLE_NAMES);
    if(!strcmp(key,"types")) return single_pass(f,SINGLE_TYPES);
    if(!strcmp(key,"flow")) return single_pass(f,SINGLE_FLOW);
    if(!strcmp(key,"block")) {
        if(f->depth+1>=sizeof f->scopes/sizeof f->scopes[0]) error("區塊巢狀過深");
        SingleScope *child=&f->scopes[++f->depth];
        *child=(SingleScope){.base=s->values.names.count};
        if(s->phase==SINGLE_FLOW) {
            child->exited=s->exited;
            child->entry=s->pending;
            s->pending=(Names){0};
            if(local_rule((LocalQuery){.kind=COPY_PENDING,.input=&child->entry,.output=&s->pending})) abort();
        }
    } else if(!strcmp(key,"pop")) {
        if(!f->depth || *cursor!='}') abort();
        ++cursor;
        s->values.names.count=scope->base;
        --f->depth;
        if(s->phase==SINGLE_FLOW) single_leave(s,scope,&f->scopes[f->depth]);
    } else if(!strcmp(key,"int")) f->type=1;
    else if(!strcmp(key,"bool")) f->type=2;
    else if(!strcmp(key,"statement")) scope->last=S_STATEMENT;
    else if(!strcmp(key,"returned")) {
        scope->last=S_RETURN;
        if(s->phase==SINGLE_FLOW) s->exited=1;
    }
    else if(!strcmp(key,"otherwise")) scope->last=S_ELSE;
    else if(!strcmp(key,"join") || !strcmp(key,"fallthrough")) {
        if(s->phase==SINGLE_FLOW) {
            if(!strcmp(key,"join")) {
                free(s->pending.items);
                s->pending=scope->joined;
                s->exited=!scope->has_exit;
            } else free(scope->joined.items);
            scope->joined=(Names){0};
            scope->has_exit=0;
        }
        scope->last=S_STATEMENT;
    }
    else if(!strcmp(key,"constant")) f->immutable=1;
    else if(!strcmp(key,"bad_main")) f->bad_main=f->start;
    else if(!strcmp(key,"bound")) {
        if(s->phase==SINGLE_FLOW && !f->initialized && !s->exited) append(&s->pending,f->name);
        f->immutable=f->initialized=0;
    }
    else if(!strcmp(key,"write_error"))
        single_flow_error(s,f->start,"靜態錯誤: const 宣告不可再次賦值");
    else if(!strcmp(key,"assigned")) {
        size_t i=declaration_index(&s->pending,s->values.names.items[f->target]);
        if(i!=SIZE_MAX) s->pending.items[i]=s->pending.items[--s->pending.count];
    }
    else if(!strcmp(key,"arm")) scope->last=S_ARM;
    else if(!strcmp(key,"declare") || !strcmp(key,"function")) {
        int fn=!strcmp(key,"function");
        SingleTable *table=fn ? &s->functions : &s->values;
        if(fn) s->result=f->type;
        if(!f->depth && s->phase==SINGLE_SYNTAX) {
            if(!f->conflict && contains(&table->names,f->name)) {
                f->conflict=f->start;
                f->duplicate_function=fn;
            }
            /* 跨類別重名不屬於 P01 正向規格，沿用原種子拒絕位置。 */
            const Names *other=fn ? &s->values.names : &s->functions.names;
            if(!f->collision && contains(other,f->name)) f->collision=f->name.p+f->name.n;
        }
        if(fn ? s->phase==SINGLE_SYNTAX : (!f->depth || s->phase!=SINGLE_SYNTAX))
            single_add(table,f->name,f->type,f->immutable);
    } else {
        if(!strcmp(key,"initial")) {
            f->initialized=1;
            if(!f->depth) s->global=f->name.p;
        } else if(strcmp(key,"condition") && strcmp(key,"return") &&
                  strcmp(key,"return_form") && strcmp(key,"assign")) abort();
        SingleExpression e={.mode=key,.symbols=s,.expected=f->type};
        (void)single_chain(&e,0);
        s->global=NULL;
    }
    return 0;
}

static void check_single_file(void) {
    SingleFile f={0};
    SeedMachine machine={.context=&f,.host=single_file_host};
    if(voiles_single_file_entry(&machine)) abort();
    free(f.symbols.pending.items);
    free(f.symbols.values.names.items);
    free(f.symbols.values.bindings);
    free(f.symbols.functions.names.items);
    free(f.symbols.functions.bindings);
}
