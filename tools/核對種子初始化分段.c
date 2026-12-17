/* 直接驗證真實宿主與重建 voil 單元，不讓來源語句解析預算遮蔽集合邊界。 */
#include <assert.h>
#include <time.h>
#define main seed_unused_main
#include "seed.c"
#undef main

enum { BOUNDARY=8192, LARGE=2*BOUNDARY+1 };
static char spelling[LARGE][24];
static Span entries[LARGE];

static void expect_order(Names actual,const Span *expected,size_t count) {
    assert(actual.count==count);
    for(size_t i=0;i<count;i++) {
        assert(actual.items[i].p==expected[i].p);
        assert(actual.items[i].n==expected[i].n);
    }
}
static void release_names(Names *table) {
    free(table->items);
    *table=(Names){0};
}
static void fill(Names *table,size_t count) {
    for(size_t i=0;i<count;i++) append(table,entries[i]);
}

static void check_copy(size_t count) {
    fill(&uninitialized,count);
    Names snapshot=copy_pending();
    expect_order(snapshot,entries,count);
    if(count) {
        assert(snapshot.items!=uninitialized.items);
        mark_initialized(entries[count-1]);
        expect_order(snapshot,entries,count);
        expect_order(uninitialized,entries,count-1);
    }
    release_names(&snapshot);
    release_names(&uninitialized);
}

static void check_commit(size_t index) {
    fill(&uninitialized,LARGE);
    mark_initialized(entries[index]);
    assert(uninitialized.count==LARGE-1);
    for(size_t i=0;i<LARGE-1;i++)
        assert(uninitialized.items[i].p==entries[i==index ? LARGE-1 : i].p);
    /* 已不存在的名稱不能再次移除任何項目。 */
    mark_initialized(entries[index]);
    assert(uninitialized.count==LARGE-1);
    release_names(&uninitialized);
}

/* 欄位的名稱比較採拼字，不是指標身分；保留第一個相符項目的既有交換尾項次序。 */
static void check_field_commit(void) {
    Names pending={0};
    fill(&pending,LARGE);
    char same_name[24];
    memcpy(same_name,entries[BOUNDARY].p,entries[BOUNDARY].n+1);
    Span field={same_name,entries[BOUNDARY].n};
    complete_field(&pending,field);
    assert(pending.count==LARGE-1);
    for(size_t i=0;i<LARGE-1;i++)
        assert(pending.items[i].p==entries[i==BOUNDARY ? LARGE-1 : i].p);
    complete_field(&pending,field);
    assert(pending.count==LARGE-1);
    release_names(&pending);
    Span duplicate[]={entries[0],field,entries[BOUNDARY],entries[1]};
    for(size_t i=0;i<sizeof duplicate/sizeof *duplicate;i++) append(&pending,duplicate[i]);
    complete_field(&pending,entries[BOUNDARY]);
    Span expected[]={entries[0],entries[1],entries[BOUNDARY]};
    expect_order(pending,expected,3);
    release_names(&pending);
    complete_field(&pending,field);
    assert(pending.count==0 && uninitialized.count==0);
}

/* 跨段正反向搜尋必須保持各自的第一個／最後一個名稱語意。 */
static int after_index(size_t index,void *context) {
    return index>*(const size_t *)context;
}
static void check_name_search(void) {
    Names table={.items=entries,.count=LARGE,.capacity=LARGE};
    const size_t indices[]={0,BOUNDARY-1,BOUNDARY,BOUNDARY+1,LARGE-1};
    for(size_t k=0;k<sizeof indices/sizeof *indices;k++) {
        size_t i=indices[k];
        assert(first_name_index(&table,entries[i])==i);
        assert(binding_index(&table,entries[i],table.count,BY_NAME)==i);
    }
    char duplicate[24];
    memcpy(duplicate,entries[BOUNDARY].p,entries[BOUNDARY].n+1);
    Span target={duplicate,entries[BOUNDARY].n};
    Span saved=entries[LARGE-1];
    entries[LARGE-1]=target;
    assert(first_name_index(&table,target)==BOUNDARY);
    size_t cutoff=BOUNDARY;
    assert(first_name_filtered(&table,target,table.count,after_index,&cutoff)==LARGE-1);
    assert(first_name_filtered(&table,target,LARGE-1,after_index,&cutoff)==SIZE_MAX);
    assert(first_name_prefix(&table,target,BOUNDARY)==SIZE_MAX);
    assert(first_name_prefix(&table,target,BOUNDARY+1)==BOUNDARY);
    assert(binding_index(&table,target,table.count,BY_NAME)==LARGE-1);
    assert(declaration_index(&table,target)==LARGE-1);
    assert(declaration_index(&table,entries[BOUNDARY])==BOUNDARY);
    entries[LARGE-1]=saved;
    Span absent={"absent",6};
    assert(first_name_index(&table,absent)==SIZE_MAX);
    assert(binding_index(&table,absent,table.count,BY_NAME)==SIZE_MAX);
    Names empty={0};
    assert(first_name_index(&empty,target)==SIZE_MAX);
}

/* 異質資料表只提供名稱讀取，首個命中位置仍由共用 voil 單元決定。 */
static void check_structured_names(void) {
    assert(!signature_count && !record_count);
    signatures=calloc(LARGE,sizeof *signatures);
    records=calloc(LARGE,sizeof *records);
    assert(signatures && records);
    signature_count=record_count=LARGE;
    for(size_t i=0;i<LARGE;i++) {
        signatures[i].function=entries[i];
        records[i].name=entries[i];
    }
    size_t indices[]={0,BOUNDARY-1,BOUNDARY,BOUNDARY+1,LARGE-1};
    for(size_t k=0;k<sizeof indices/sizeof *indices;k++) {
        size_t i=indices[k];
        assert(signature_of(entries[i])==&signatures[i]);
        assert(record_type(entries[i])==&records[i]);
    }
    signatures[LARGE-1].function=records[LARGE-1].name=entries[BOUNDARY];
    assert(signature_of(entries[BOUNDARY])==&signatures[BOUNDARY]);
    assert(record_type(entries[BOUNDARY])==&records[BOUNDARY]);
    assert(!signature_of(entries[LARGE-1]));
    assert(!record_type(entries[LARGE-1]));
    records[0].fields=(Names){.items=entries,.count=LARGE,.capacity=LARGE};
    assert(field_index(&records[0],entries[BOUNDARY])==BOUNDARY);
    assert(field_index(&records[0],entries[LARGE-1])==LARGE-1);
    assert(collection_type_kind(entries[BOUNDARY])==RECORD_LIST_BASE+BOUNDARY);
    assert(collection_type_kind(entries[LARGE-1])==0);
    assert(collection_type_kind((Span){"list[int]",9})==1);
    free(signatures);
    free(records);
    signatures=NULL;
    records=NULL;
    signature_count=record_count=0;
    assert(!signature_of(entries[0]) && !record_type(entries[0]));
}

/* 驗證呼叫圖反向邊、未命中目標及別名前綴最大值。 */
static void check_call_edges(void) {
    assert(!functions.count && !call_checks.count);
    fill(&functions,2);
    call_checks.items=calloc(LARGE,sizeof *call_checks.items);
    assert(call_checks.items);
    call_checks.count=call_checks.capacity=LARGE;
    CallNode nodes[2]={{.incoming=SIZE_MAX},{.incoming=SIZE_MAX}};
    CallGraph graph={.nodes=nodes,.node_count=2};
    for(size_t i=0;i<LARGE;i++) call_checks.items[i].target=entries[i%2];
    call_checks.items[BOUNDARY].target=entries[2];
    build_call_edges(&graph);
    assert(!graph.cursor && !graph.mode);
    for(size_t slot=0;slot<2;slot++) {
        size_t edge=nodes[slot].incoming;
        for(size_t i=LARGE;i>0;i--) {
            size_t j=i-1;
            if(j==BOUNDARY || j%2!=slot) continue;
            assert(edge==j && call_checks.items[edge].callee==slot);
            edge=call_checks.items[edge].next;
        }
        assert(edge==SIZE_MAX);
    }
    assert(call_checks.items[BOUNDARY].callee==SIZE_MAX);
    free(call_checks.items);
    memset(&call_checks,0,sizeof call_checks);
    release_names(&functions);
}
static void check_alias_prefix(void) {
    last_alias_read=calloc(LARGE,sizeof *last_alias_read);
    assert(last_alias_read);
    last_alias_read[BOUNDARY-1]=7;
    last_alias_read[BOUNDARY]=11;
    last_alias_read[LARGE-1]=19;
    CallGraph graph={0};
    advance_alias_reads(&graph,0);
    assert(!graph.last_read && !graph.aliases_seen);
    advance_alias_reads(&graph,BOUNDARY);
    assert(graph.last_read==7 && graph.aliases_seen==BOUNDARY);
    advance_alias_reads(&graph,LARGE);
    assert(graph.last_read==19 && graph.aliases_seen==LARGE);
    advance_alias_reads(&graph,LARGE);
    assert(graph.last_read==19 && !graph.mode);
    graph.aliases_seen=graph.last_read=0;
    advance_alias_reads(&graph,LARGE);
    assert(graph.last_read==19 && graph.aliases_seen==LARGE && !graph.mode);
    free(last_alias_read);
    last_alias_read=NULL;
}
static void check_method_boundaries(void) {
    assert(!method_count);
    methods=calloc(LARGE,sizeof *methods);
    assert(methods);
    method_count=LARGE;
    Span receiver={"Box",3}, integer={"int",3}, boolean={"bool",4};
    for(size_t i=0;i<LARGE;i++) methods[i]=(Method){.record=receiver,.name=entries[i],.type=integer};
    methods[BOUNDARY-1].type=boolean;
    methods[LARGE-1].name=entries[BOUNDARY];
    assert(find_method(methods[BOUNDARY-1])==BOUNDARY-1);
    assert(find_method(methods[BOUNDARY])==BOUNDARY);
    assert(find_method(methods[LARGE-1])==BOUNDARY);
    Method key=methods[BOUNDARY-1];
    key.type=integer;
    assert(find_method(key)==method_count);
    key=methods[BOUNDARY+1];
    key.type=(Span){0};
    assert(find_method(key)==method_count);
    methods[LARGE-1]=key;
    assert(find_method(key)==LARGE-1);
    free(methods);
    methods=NULL;
    method_count=0;
    assert(find_method(key)==0);
}

/* 讓檢查階段與佇列本身跨越多段，而不是只測試建圖。 */
static void check_graph_passes(void) {
    fill(&functions,2);
    append(&async_functions,entries[1]);
    call_checks.items=calloc(LARGE,sizeof *call_checks.items);
    assert(call_checks.items);
    call_checks.count=call_checks.capacity=LARGE;
    for(size_t i=0;i<LARGE;i++) {
        call_checks.items[i].caller=0;
        call_checks.items[i].target=entries[0];
    }
    call_checks.items[0].target=entries[1];
    call_checks.items[0].awaited=1;
    for(int scenario=0;scenario<3;scenario++) {
        CallNode nodes[2]={{.incoming=SIZE_MAX},{.incoming=SIZE_MAX}};
        CallGraph graph={.nodes=nodes,.node_count=2};
        call_checks.items[BOUNDARY].active_view=scenario!=0;
        call_checks.items[LARGE-1].awaited=scenario==2;
        build_call_edges(&graph);
        int result=check_graph(&graph);
        assert(result==(scenario==2 ? 1 : scenario==1 ? 3 : 0));
        if(scenario==1) assert(graph.current==BOUNDARY);
        if(scenario==2) assert(graph.current==LARGE-1);
        if(!result) assert(nodes[0].waits && graph.front==graph.back);
    }
    free(call_checks.items);
    memset(&call_checks,0,sizeof call_checks);
    release_names(&async_functions);
    release_names(&functions);
}
static void check_signature_passes(void) {
    Span main_name={"main",4};
    append(&functions,main_name);
    append(&functions,entries[0]);
    append(&functions,entries[1]);
    append(&seed_bool_functions,entries[1]);
    for(size_t i=0;i<LARGE;i++) {
        append(&calls,entries[0]);
        append(&seed_bool_calls,entries[1]);
    }
    assert(verify_signatures()==0);
    calls.items[0]=entries[1];
    seed_bool_calls.items[LARGE-1]=entries[0];
    /* 較後區段的 bool 驗證必須優先於較早區段的 scalar 驗證。 */
    assert(verify_signatures()==1);
    seed_bool_calls.items[LARGE-1]=entries[1];
    assert(verify_signatures()==2);
    calls.items[0]=entries[0];
    calls.items[LARGE-1]=entries[2];
    assert(verify_signatures()==9);
    release_names(&calls);
    release_names(&seed_bool_calls);
    release_names(&seed_bool_functions);
    release_names(&functions);
}

/* 驗證真實具名解析與槽位提交；每次呼叫保有獨立 given 表。 */
static void check_argument_mapping(void) {
    SeedSignature sig={.names={.items=entries,.count=LARGE,.capacity=LARGE}};
    unsigned char *given=calloc(LARGE,1), *other=calloc(LARGE,1);
    assert(given && other);
    ArgumentOrder order={.signature=&sig,.given=given};
    ArgumentOrder nested={.signature=&sig,.given=other};
    const char *saved_source=source,*saved_cursor=cursor;
    source=cursor="42";
    assert(argument_slot(&order,0)==0 && !order.named && given[0]);
    const size_t slots[]={LARGE-1,BOUNDARY,BOUNDARY-1,BOUNDARY+1};
    for(size_t k=0;k<sizeof slots/sizeof *slots;k++) {
        size_t slot=slots[k];
        char input[48];
        int length=snprintf(input,sizeof input,"%s=42",spelling[slot]);
        assert(length>0 && (size_t)length<sizeof input);
        source=cursor=input;
        assert(argument_slot(&order,k+1)==slot);
        assert(order.named && given[slot] && !strcmp(cursor,"42"));
        assert(!other[slot]);
        source=cursor=input;
        assert(argument_slot(&nested,k)==slot && other[slot]);
    }
    assert(!given[1] && !other[0]);
    source=saved_source;
    cursor=saved_cursor;
    free(given);
    free(other);
}

/* 同拼字不代表同一宣告；部分初始化表須保留首筆來源身分。 */
static void check_membership_and_partials(void) {
    Names table={.items=entries,.count=LARGE,.capacity=LARGE};
    Names empty={0};
    assert(!contains(&empty,entries[0]));
    assert(contains(&table,entries[BOUNDARY-1]));
    assert(contains(&table,entries[BOUNDARY]));
    assert(contains(&table,entries[LARGE-1]));
    assert(!contains(&table,(Span){"absent",6}));
    char duplicate[24];
    memcpy(duplicate,entries[BOUNDARY].p,entries[BOUNDARY].n+1);
    Span spelling_only={duplicate,entries[BOUNDARY].n};
    assert(contains(&table,spelling_only));
    assert(!partial_count && !pending_fields(entries[0]));
    partials=calloc(LARGE,sizeof *partials);
    assert(partials);
    partial_count=LARGE;
    for(size_t i=0;i<LARGE;i++) partials[i].owner=entries[i];
    assert(!pending_fields(spelling_only));
    assert(pending_fields(entries[BOUNDARY-1])==&partials[BOUNDARY-1].pending);
    assert(pending_fields(entries[BOUNDARY])==&partials[BOUNDARY].pending);
    assert(pending_fields(entries[LARGE-1])==&partials[LARGE-1].pending);
    /* 原規則只比對來源指標；跨度長度與後續同身分項目不能改變結果。 */
    Span shorter={entries[BOUNDARY].p,1};
    partials[LARGE-1].owner=shorter;
    assert(pending_fields(shorter)==&partials[BOUNDARY].pending);
    assert(!pending_fields(entries[LARGE-1]));
    append(&partials[BOUNDARY].pending,entries[0]);
    assert(pending_fields(shorter)->count==1);
    assert(!partials[LARGE-1].pending.count);
    release_names(&partials[BOUNDARY].pending);
    free(partials);
    partials=NULL;
    partial_count=0;
    assert(!pending_fields(shorter));
}

/* 使用真實初代解析及後代產碼，對照跨 2048 形參邊界的完整 C 文字。 */
static void check_argument_output(void) {
    const size_t count=2049;
    SeedSignature sig={.function={"wide",4},.scalar=1,.result={"int",3},
                       .names={.items=entries,.count=count,.capacity=count}};
    for(size_t i=0;i<count;i++) append(&sig.types,(Span){"int",3});
    size_t capacity=count*48+32;
    char *input=malloc(capacity);
    assert(input && !locals.count && !call_depth);
    size_t used=0;
    input[used++]='(';
    for(size_t i=0;i<count;i++) {
        int length=snprintf(input+used,capacity-used,"%s%s:int",i?",":"",spelling[i]);
        assert(length>0 && (size_t)length<capacity-used);
        used+=(size_t)length;
    }
    strcpy(input+used,")->int");
    const char *saved_source=source,*saved_cursor=cursor;
    FILE *saved_out=out;
    out=tmpfile();
    assert(out);
    source=cursor=input;
    scalar_declaration(&sig,0,input);
    assert(!*cursor && locals.count==count);
    release_names(&locals);
    /* 反向具名求值，宣告順序傳入；跨段不能重新開始逗號或參數狀態。 */
    used=0;
    for(size_t i=count;i>0;i--) {
        int length=snprintf(input+used,capacity-used,"%s%s=42",i==count?"":",",spelling[i-1]);
        assert(length>0 && (size_t)length<capacity-used);
        used+=(size_t)length;
    }
    strcpy(input+used,")");
    source=cursor=input;
    multi_call(&sig);
    assert(!*cursor && !call_depth);
    assert(!fflush(out));
    rewind(out);
    int byte;
    while((byte=fgetc(out))!=EOF) assert(putchar(byte)!=EOF);
    assert(!ferror(out) && !fclose(out));
    puts("\n大型形參產碼比對完成");
    out=saved_out;
    source=saved_source;
    cursor=saved_cursor;
    free(input);
    release_names(&sig.types);
}

/* 混合形參第一項已由普通函式頭解析，後續 2048／2049 項
   分別命中段末及跨段；比較完整簽章與字串資源初始化產碼。 */
static void check_mixed_header(size_t count) {
    assert(count==2049 || count==2050);
    assert(!signature_count && !signatures && !locals.count && !multi_parameters.count);
    assert(!text_locals.count && !text_results.count);
    size_t capacity=count*48+32;
    char *input=malloc(capacity);
    assert(input);
    size_t used=0;
    for(size_t i=1;i<count;i++) {
        const char *type=(i==2047 || i==2048 || i==2049)?"str":"int";
        int length=snprintf(input+used,capacity-used,",%s:%s",spelling[i],type);
        assert(length>0 && (size_t)length<capacity-used);
        used+=(size_t)length;
    }
    strcpy(input+used,")->str");
    const char *saved_source=source,*saved_cursor=cursor;
    FILE *saved_out=out;
    int saved_text=uses_text,saved_result=text_result,saved_bool=seed_returns_bool;
    uses_text=text_result=seed_returns_bool=0;
    out=tmpfile();
    assert(out);
    source=cursor=input;
    Span function={"mixed_wide",10};
    multi_signature(function,entries[0],(Span){"",0});
    assert(!*cursor && signature_count==1);
    assert(locals.count==count && multi_parameters.count==count);
    assert(signatures[0].names.count==count && signatures[0].types.count==count);
    assert(text_locals.count==count-2047 && text_result && uses_text && !seed_returns_bool);
    assert(text_results.count==1 && same(text_results.items[0],function));
    for(size_t i=0;i<count;i++) {
        assert(same(signatures[0].names.items[i],entries[i]));
        assert(same(locals.items[i],entries[i]));
        assert(same(multi_parameters.items[i],entries[i]));
        if(i) assert(is(signatures[0].types.items[i],i>=2047?"str":"int"));
        else assert(!signatures[0].types.items[i].n);
    }
    for(size_t i=0;i<text_locals.count;i++) assert(same(text_locals.items[i],entries[2047+i]));
    assert(!fflush(out));
    rewind(out);
    int byte;
    while((byte=fgetc(out))!=EOF) assert(putchar(byte)!=EOF);
    assert(!ferror(out) && !fclose(out));
    printf("\n混合形參邊界 %zu 通過\n",count);
    release_names(&signatures[0].names);
    release_names(&signatures[0].types);
    free(signatures);
    signatures=NULL;
    signature_count=0;
    release_names(&locals);
    release_names(&multi_parameters);
    release_names(&text_locals);
    release_names(&text_results);
    out=saved_out;
    source=saved_source;
    cursor=saved_cursor;
    uses_text=saved_text;
    text_result=saved_result;
    seed_returns_bool=saved_bool;
    free(input);
}

/* 不經來源表規模限制，直接驗證建構分段與最後完整性檢查。 */
static void check_record_construction(void) {
    SeedRecord record={.fields={.items=entries,.count=LARGE,.capacity=LARGE}};
    record.defaults.items=calloc(LARGE,sizeof *record.defaults.items);
    assert(record.defaults.items);
    record.defaults.count=record.defaults.capacity=LARGE;
    Names supplied={0},pending={0};
    append(&supplied,entries[0]);
    append(&supplied,entries[2048]);
    append(&supplied,entries[LARGE-1]);
    RecordQuery q={.op=CONSTRUCT_RECORD,.type=&record,.supplied=&supplied,.pending=&pending,.mutable=1};
    assert(record_rule(q)==0);
    assert(pending.count==LARGE-3);
    size_t index=0;
    for(size_t i=0;i<LARGE;i++) {
        if(i==0 || i==2048 || i==LARGE-1) continue;
        assert(pending.items[index++].p==entries[i].p);
    }
    release_names(&pending);
    q.mutable=0;
    assert(record_rule(q)==2 && pending.count==LARGE-3);
    release_names(&pending);
    q.element=1;
    assert(record_rule(q)==1 && !pending.count);
    q.element=0;
    record.fields.count=3;
    q.supplied=&record.fields;
    assert(record_rule(q)==0 && !pending.count);
    record.fields.count=0;
    assert(record_rule(q)==0 && !pending.count);
    free(record.defaults.items);
    release_names(&supplied);
}

/* 比較空結構、純量結構與跨多段混合欄位的完整配置及清理產碼。 */
static void check_record_layout(void) {
    assert(!records && !record_count);
    records=calloc(3,sizeof *records);
    assert(records);
    record_count=3;
    const size_t counts[]={0,2048,LARGE};
    for(size_t r=0;r<record_count;r++) {
        SeedRecord *record=&records[r];
        record->fields=(Names){.items=entries,.count=counts[r],.capacity=counts[r]};
        for(size_t i=0;i<counts[r];i++) {
            int text=r==2 && (i%2048==0 || i%2048==2047);
            append(&record->types,text?(Span){"str",3}:(Span){"int",3});
            record->owns_text |= text;
        }
    }
    FILE *stream=tmpfile();
    assert(stream);
    emit_record_types(stream);
    assert(!fflush(stream));
    rewind(stream);
    int byte;
    while((byte=fgetc(stream))!=EOF) assert(putchar(byte)!=EOF);
    assert(!ferror(stream) && !fclose(stream));
    puts("大型結構配置及清理產碼比對完成");
    for(size_t r=0;r<record_count;r++) release_names(&records[r].types);
    free(records);
    records=NULL;
    record_count=0;
}

/* 全域載入跨多段，布林不占整數槽位，義務只清空一次。
   可變性以來源身分登錄，避免同拼字的其他宣告被誤合併。 */
static void check_global_slots(void) {
    assert(!single_globals.count && !single_booleans.count && !single_mutable.count);
    assert(!single_pending.count && !locals.count && !bool_vars.count && !bool_consts.count);
    assert(!mutable_slots.count && !uninitialized.count);
    fill(&single_globals,LARGE);
    const size_t flags[]={0,2047,2048,LARGE-1};
    for(size_t i=0;i<sizeof flags/sizeof *flags;i++) append(&single_booleans,entries[flags[i]]);
    append(&single_mutable,entries[0]);
    append(&single_mutable,entries[2048]);
    append(&single_mutable,entries[2049]);
    append(&single_pending,entries[0]);
    append(&single_pending,entries[2049]);
    char duplicate[24];
    memcpy(duplicate,entries[2049].p,entries[2049].n+1);
    Span distinct={duplicate,entries[2049].n};
    append(&mutable_slots,distinct);
    append(&mutable_slots,entries[0]);
    append(&uninitialized,(Span){"old",3});
    for(int repeat=0;repeat<2;repeat++) {
        locals.count=bool_vars.count=bool_consts.count=0;
        load_single_globals();
        Span vars[]={entries[0],entries[2048]};
        Span constants[]={entries[2047],entries[LARGE-1]};
        Span obligations[]={entries[0],entries[2049]};
        Span mutable_expected[]={distinct,entries[0],entries[2048],entries[2049]};
        expect_order(bool_vars,vars,2);
        expect_order(bool_consts,constants,2);
        expect_order(uninitialized,obligations,2);
        expect_order(mutable_slots,mutable_expected,4);
        assert(locals.count==LARGE-4);
        size_t j=0;
        for(size_t i=1;i<LARGE-1;i++) {
            if(i==2047 || i==2048) continue;
            assert(locals.items[j++].p==entries[i].p);
        }
        assert(j==locals.count);
    }
    release_names(&single_globals);
    release_names(&single_booleans);
    release_names(&single_mutable);
    release_names(&single_pending);
    release_names(&locals);
    release_names(&bool_vars);
    release_names(&bool_consts);
    release_names(&mutable_slots);
    load_single_globals();
    assert(!uninitialized.count);
    release_names(&uninitialized);
}
static void check_shared_slots(void) {
    assert(!shared_text.count && !locals.count);
    size_t saved_count=imported_text_count;
    int saved_entry=reading_imported_entry;
    fill(&shared_text,LARGE);
    for(int hidden=0;hidden<2;hidden++) {
        reading_imported_entry=hidden;
        imported_text_count=2049;
        append(&locals,(Span){"existing",8});
        load_shared_slots();
        assert(locals.count==LARGE+1 && is(locals.items[0],"existing"));
        for(size_t i=0;i<LARGE;i++) {
            Span actual=locals.items[i+1];
            if(hidden && i<imported_text_count) assert(!actual.n && actual.p && !*actual.p);
            else assert(actual.p==entries[i].p && actual.n==entries[i].n);
        }
        locals.count=0;
    }
    release_names(&shared_text);
    load_shared_slots();
    assert(!locals.count);
    release_names(&locals);
    imported_text_count=saved_count;
    reading_imported_entry=saved_entry;
}

/* 來源事件與診斷合併均跨段，逐行核對真實文字及行列。 */
static void check_delimiter_line(FILE *stream,size_t row,const char *reason) {
    char actual[256],expected[256];
    assert(fgets(actual,sizeof actual,stream));
    int length=snprintf(expected,sizeof expected,"%s:%zu:1: 語法錯誤: %s\n",file,row,reason);
    assert(length>0 && (size_t)length<sizeof expected && !strcmp(actual,expected));
    assert(fputs(actual,stdout)>=0);
}
static void check_delimiter_boundaries(void) {
    const size_t count=2050;
    const char *saved_source=source,*saved_cursor=cursor;
    FILE *stream=tmpfile();
    assert(stream && !tokens);
    source=cursor="{ \"{}\" # }\r\n } \"escaped \\\" quote\"";
    assert(!collect_single_delimiters(stream));
    assert(!fflush(stream) && ftell(stream)==0);
    assert(!fclose(stream));

    const char prefix[]="}\r\n\"{}\"\r\n# { }\r\n";
    const char pair[]="{\r\n\"broken\r\n";
    size_t capacity=sizeof prefix+count*(sizeof pair-1)+4;
    char *input=malloc(capacity);
    assert(input);
    size_t used=sizeof prefix-1;
    memcpy(input,prefix,used);
    for(size_t i=0;i<count;i++) {
        memcpy(input+used,pair,sizeof pair-1);
        used+=sizeof pair-1;
    }
    memcpy(input+used,"\"\"\"",4);
    source=cursor=input;
    stream=tmpfile();
    assert(stream);
    assert(collect_single_delimiters(stream)==2*count+2);
    assert(!fflush(stream));
    rewind(stream);
    check_delimiter_line(stream,1,"不成對的區塊右大括號");
    for(size_t i=0;i<count;i++) {
        check_delimiter_line(stream,4+2*i,"區塊左大括號缺少右大括號");
        check_delimiter_line(stream,5+2*i,"字串缺少結束雙引號");
    }
    check_delimiter_line(stream,4+2*count,"多行註解缺少結束標記");
    assert(fgetc(stream)==EOF && !ferror(stream) && !fclose(stream));
    source=saved_source;
    cursor=saved_cursor;
    free(input);
}

/* 寬鬆掃描、嚴格產碼與小數探測均跨過分段，保留來源游標。 */
static void check_quote_fraction(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    FILE *saved_out=out;
    char *input=malloc(LARGE+16);
    assert(input && !tokens);
    input[0]='"';
    memset(input+1,'a',LARGE);
    input[2048]='\\'; input[2049]='"';
    input[8192]='\\'; input[8193]='\\';
    input[16384]='?'; input[16385]='?';
    strcpy(input+LARGE+1,"\";");
    source=input; cursor=input+1;
    assert(scan_quoted_body(0) && cursor==input+LARGE+1);
    cursor=input+1;
    assert(scan_quoted_end(1) && cursor==input+LARGE+2);
    cursor=input;
    default_value((Span){"str",3});
    assert(cursor==input+LARGE+2);
    cursor=input;
    out=tmpfile();
    assert(out);
    string_literal();
    assert(cursor==input+LARGE+2);
    assert(!fflush(out));
    rewind(out);
    for(const char *c=input;c<input+LARGE+2;c++) {
        if(*c=='?') { assert(fgetc(out)=='\\'); assert(putchar('\\')!=EOF); }
        assert(fgetc(out)==(unsigned char)*c);
        assert(putchar(*c)!=EOF);
    }
    assert(fgetc(out)==EOF && !ferror(out) && !fclose(out));
    puts("\n長字串產碼一致");
    out=saved_out;
    source=cursor="abc\\\r\nnext\"";
    assert(!scan_quoted_end(1) && *cursor=='\n');
    source=cursor="abc\\";
    assert(!scan_quoted_end(0) && !*cursor);
    source=cursor="abc\nnext\"";
    assert(!scan_quoted_body(1) && *cursor=='\n');
    memset(input,'1',LARGE);
    strcpy(input+LARGE,".2;");
    source=cursor=input;
    assert(decimal_operand() && cursor==source);
    strcpy(input+LARGE,".x;");
    assert(!decimal_operand() && cursor==source);
    strcpy(input+LARGE,";");
    assert(!decimal_operand() && cursor==source);
    source=saved_source;
    cursor=saved_cursor;
    free(input);
    puts("小數探測及字串游標通過");
}

/* 名稱、數字、診斷跨度及精簡記號讀取各自保留原游標。 */
static void check_source_spans(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    int saved_program=program_diagnostics;
    DiagnosticSite saved_diagnostic=diagnostic;
    const char *saved_last=last_emitted_site;
    char *input=malloc(LARGE+16);
    assert(input && !tokens && !public_cli && !rust && !host_imported);
    memset(input,'a',LARGE);
    input[2048]='_'; input[8192]='9';
    strcpy(input+LARGE,";");
    source=cursor=input;
    Span found=peek_word();
    assert(found.p==input && found.n==LARGE && cursor==input);
    found=name();
    assert(found.p==input && found.n==LARGE && cursor==input+LARGE);
    cursor=input;
    assert(scan_seed_symbol(NULL)=='a' && cursor==input+LARGE);
    cursor=input;
    program_diagnostics=1;
    statement_site();
    assert(diagnostic.origin.token.p==input && diagnostic.origin.token.n==LARGE && cursor==input);
    program_diagnostics=saved_program;
    diagnostic=saved_diagnostic;
    last_emitted_site=saved_last;
    memset(input,'1',LARGE);
    strcpy(input+LARGE,"a;");
    cursor=input;
    found=peek_word();
    assert(found.n==0 && cursor==input);
    assert(scan_seed_symbol(NULL)=='1' && cursor==input+LARGE);
    assert(name().n==1 && *cursor==';');
    source=cursor="alpha99+42";
    SeedToken rows[]={{0,7,2},{7,8,5},{8,10,3},{10,10,9}};
    tokens=rows;
    token_count=sizeof rows/sizeof *rows;
    assert(peek_word().n==7 && cursor==source);
    assert(name().n==7 && cursor==source+7);
    assert(scan_seed_symbol(NULL)=='+' && cursor==source+8);
    assert(scan_seed_symbol(NULL)=='4' && cursor==source+10);
    tokens=NULL; token_count=0;
    source=saved_source;
    cursor=saved_cursor;
    free(input);
    puts("大型名稱、數字與記號跨度通過");
}

/* 各拒絕案例獨立程序，檢查真實錯誤退出及來源游標。 */
static int quote_rejection(const char *kind) {
    static char input[8200];
    file="quote-rejection";
    input[0]='"';
    memset(input+1,'a',8192);
    char *tail=input+8193;
    if(!strcmp(kind,"quote-invalid-escape")) strcpy(tail,"\\q\"");
    else if(!strcmp(kind,"quote-trailing-escape")) strcpy(tail,"\\");
    else if(!strcmp(kind,"quote-unclosed")) *tail=0;
    else if(!strcmp(kind,"quote-newline")) strcpy(tail,"\n\"");
    else if(!strcmp(kind,"quote-non-ascii")) { tail[0]=(char)0xc3; tail[1]=(char)0xa9; tail[2]='"'; tail[3]=0; }
    else if(!strcmp(kind,"quote-token-end")) {
        strcpy(tail,"\"");
        static SeedToken rows[]={{0,8193,4},{8193,8194,5},{8194,8194,9}};
        tokens=rows;
        token_count=sizeof rows/sizeof *rows;
    } else return 2;
    source=cursor=input;
    out=stdout;
    string_literal();
    return 99;
}

/* 註解內部換行與外部換行必須區別，跨段保留診斷起點。 */
static void check_trivia_boundaries(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    const char block[]=" \t\"\"\"inside\r\n# { }\"\"\"";
    const char line[]="# { \"\r\n";
    char *input=malloc(LARGE*(sizeof block+sizeof line)+32);
    assert(input && !tokens);
    const size_t sizes[]={0,2047,2048,2049,LARGE};
    for(size_t k=0;k<sizeof sizes/sizeof *sizes;k++) {
        size_t n=sizes[k],used=0;
        for(size_t i=0;i<n;i++) {
            memcpy(input+used,block,sizeof block-1);
            used+=sizeof block-1;
        }
        strcpy(input+used," \tvalue");
        source=cursor=input;
        assert(scan_source_trivia()==0 && cursor==input+used+2);
        strcpy(input+used,"\r\n value");
        cursor=input;
        assert(scan_source_trivia()==1 && cursor==input+used+3);
        strcpy(input+used," \t\"\"\"broken");
        cursor=input;
        assert(scan_source_trivia()==-1 && cursor==input+used+2);
        used=0;
        for(size_t i=0;i<n;i++) {
            memcpy(input+used,line,sizeof line-1);
            used+=sizeof line-1;
        }
        strcpy(input+used,"# EOF");
        cursor=input;
        assert(scan_source_trivia()==(n!=0) && cursor==input+used+5);
    }
    source=cursor="  \t";
    assert(!scan_source_trivia() && !*cursor);
    source=cursor="\"ordinary\"";
    assert(!scan_source_trivia() && cursor==source);
    source=saved_source;
    cursor=saved_cursor;
    free(input);
    puts("空白及註解跨段通過");
}

/* 精簡記號查詢可倒退，空白間隙與檔尾仍遵循原 lower_bound。
   數字欄位可包含任意長度的前導零，不截斷無號最大值。 */
static void check_token_lookup(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    assert(!tokens && !token_count);
    char *input=malloc(LARGE*4+1);
    SeedToken *table=malloc((LARGE+1)*sizeof *table);
    assert(input && table);
    for(size_t i=0;i<LARGE;i++) {
        memcpy(input+4*i,"ab  ",4);
        table[i]=(SeedToken){4*i,4*i+2,2};
    }
    input[LARGE*4]=0;
    table[LARGE]=(SeedToken){LARGE*4,LARGE*4,9};
    source=input; tokens=table; token_count=LARGE+1;
    for(size_t i=LARGE;i>0;i--) {
        cursor=input+4*(i-1);
        assert(current_token()==&table[i-1]);
        cursor+=2;
        assert(current_token()==&table[i]);
        ++cursor;
        assert(current_token()==&table[i]);
    }
    cursor=input+LARGE*4;
    assert(current_token()==&table[LARGE]);
    tokens=NULL; token_count=0;
    free(table); free(input);
    source=saved_source; cursor=saved_cursor;
    char *row=malloc(LARGE+64);
    assert(row);
    memset(row,'0',LARGE);
    int length=snprintf(row+LARGE,64,"%zu\n",SIZE_MAX);
    assert(length>0 && length<64);
    const char *next=row;
    assert(token_number(&next,'\n')==SIZE_MAX && next==row+LARGE+(size_t)length);
    next="0000 42\n";
    assert(token_number(&next,' ')==0);
    assert(token_number(&next,'\n')==42 && !*next);
    free(row);
    puts("精簡記號查詢及數值欄位通過");
}

static int token_rejection(const char *kind) {
    file="token-rejection";
    source=cursor="ab  ";
    if(!strcmp(kind,"token-interior") || !strcmp(kind,"token-after-eof")) {
        static SeedToken rows[]={{0,2,2},{4,4,9}};
        tokens=rows;
        token_count=kind[6]=='i' ? 2 : 1;
        cursor=source+(kind[6]=='i' ? 1 : 4);
        (void)current_token();
    } else {
        const char *row;
        static char wide[16450];
        if(!strcmp(kind,"token-number-empty")) row=" ";
        else if(!strcmp(kind,"token-number-separator")) row="1\n";
        else if(!strcmp(kind,"token-number-overflow")) {
            memset(wide,'0',16385);
            int length=snprintf(wide+16385,sizeof wide-16385,"%zu0 ",SIZE_MAX);
            assert(length>0 && (size_t)length<sizeof wide-16385);
            row=wide;
        } else return 2;
        (void)token_number(&row,' ');
    }
    return 99;
}

/* 用真實載入路徑驗證跨段表、長跨度、字串跳脫及 EOF。 */
static void check_token_load(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    assert(!tokens && !token_count);
    char *input=malloc(LARGE*4+16),*rows=malloc((LARGE+2)*64);
    assert(input && rows);
    size_t used=0;
    for(size_t i=0;i<LARGE;i++) {
        memcpy(input+4*i,"ab  ",4);
        int n=snprintf(rows+used,64,"2 %zu %zu\n",4*i,4*i+2);
        assert(n>0 && n<64);
        used+=(size_t)n;
    }
    const size_t end=4*(size_t)LARGE;
    input[end]=0;
    int n=snprintf(rows+used,64,"9 %zu %zu\n",end,end);
    assert(n>0 && n<64);
    source=cursor=input;
    read_tokens(rows);
    assert(cursor==source && token_count==LARGE+1);
    for(size_t i=0;i<LARGE;i++) {
        assert(tokens[i].start==4*i && tokens[i].end==4*i+2 && tokens[i].kind==2);
    }
    assert(tokens[LARGE].kind==9 && tokens[LARGE].start==end && tokens[LARGE].end==end);
    free(tokens); tokens=NULL; token_count=0;

    memset(input,'a',LARGE); input[LARGE]=0;
    validate_span((SeedToken){0,LARGE,2});
    memset(input,'7',LARGE);
    validate_span((SeedToken){0,LARGE,3});
    input[0]='"'; input[LARGE]='7'; input[LARGE+1]='"'; input[LARGE+2]=0;
    input[2048]='\\'; input[2049]='"';
    input[8192]='\\'; input[8193]='\n';
    validate_span((SeedToken){0,LARGE+2,4});
    assert(cursor==source);
    source=cursor="";
    read_tokens("9 0 0\n");
    assert(token_count==1 && tokens[0].kind==9 && cursor==source);
    free(tokens); tokens=NULL; token_count=0;
    source=saved_source; cursor=saved_cursor;
    free(input); free(rows);
    puts("精簡記號跨度及表載入通過");
}

static int token_span_rejection(const char *kind) {
    static char input[16390];
    file="token-span-rejection";
    source=cursor=input;
    if(!strcmp(kind,"span-name")) {
        memset(input,'a',16385); input[16384]='!';
        validate_span((SeedToken){0,16385,2});
    } else if(!strcmp(kind,"span-int")) {
        memset(input,'1',16385); input[16384]='a';
        validate_span((SeedToken){0,16385,3});
    } else if(!strcmp(kind,"span-quote") || !strcmp(kind,"span-escape")) {
        memset(input,'a',16385);
        input[0]='"'; input[16384]=kind[5]=='q' ? '"' : '\\'; input[16385]='"';
        validate_span((SeedToken){0,16386,4});
    } else if(!strcmp(kind,"span-row-position")) {
        source=cursor="ab cd"; read_tokens("2 0 2\n2 2 5\n9 5 5\n");
    } else if(!strcmp(kind,"span-row-kind")) {
        source=cursor="ab"; read_tokens("7 0 2\n9 2 2\n");
    } else if(!strcmp(kind,"span-row-eof")) {
        source=cursor="ab"; read_tokens("2 0 2\n9 2 2\n9 2 2\n");
    } else if(!strcmp(kind,"span-row-zero")) {
        source=cursor="ab"; read_tokens("2 0 0\n9 2 2\n");
    } else return 2;
    return 99;
}

/* 大型空白、符號鏈及宣告重掃均保留原邊界。 */
static void check_source_boundaries(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    int saved_public=public_cli;
    DiagnosticSite saved_diagnostic=diagnostic;
    char *input=malloc(LARGE*2+64);
    SeedToken *table=malloc((LARGE+1)*sizeof *table);
    assert(input && table && !tokens && !token_count);
    input[0]='x'; memset(input+1,' ',LARGE);
    input[2048]='\n'; input[LARGE+1]=0;
    assert(trim_source(input+LARGE+1,input,1,0)==input+1);
    assert(trim_source(input+LARGE+1,input,0,0)==input+2049);
    assert(trim_source(input+LARGE+1,input+8192,1,0)==input+8192);
    assert(trim_source(input+1,NULL,0,1)==input+2048);
    input[2048]='\t';
    assert(trim_source(input+1,NULL,0,1)==input+LARGE+1);

    memset(input,'+',LARGE); input[LARGE]=0;
    for(size_t i=0;i<LARGE;i++) table[i]=(SeedToken){i,i+1,5};
    table[LARGE]=(SeedToken){LARGE,LARGE,9};
    source=cursor=input; tokens=table; token_count=LARGE+1;
    assert(scan_symbol_chain(table,LARGE)==table+LARGE-1);
    assert(take(input) && cursor==input+LARGE);
    cursor=input;
    table[2048].kind=2;
    assert(!take(input) && cursor==input);
    tokens=NULL; token_count=0;

    for(size_t i=0;i<LARGE;i++) memcpy(input+2*i,"a ",2);
    strcpy(input+2*LARGE,"\n\"\"\"comment\"\"\" next");
    source=input;
    cursor=input+2*LARGE+15;
    /* 最後一筆來源記號之後有外部換行及註解。 */
    const char *end=strstr(input,"next");
    assert(end);
    cursor=input;
    assert(declaration_separator(end)==1 && cursor==end);
    public_cli=1;
    diagnostic.origin=(SourceSpan){file,source,{input,1}};
    finish_declaration();
    assert(cursor==end);
    public_cli=saved_public;
    diagnostic=saved_diagnostic;
    source=saved_source; cursor=saved_cursor;
    free(input); free(table);
    puts("來源游標、符號鏈及宣告重掃通過");
}

static void check_final_source_scans(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    assert(!tokens);
    char *input=malloc(LARGE+32);
    assert(input);
    input[0]='0'; input[1]='x';
    memset(input+2,'0',LARGE);
    strcpy(input+LARGE+2,"2a;");
    source=cursor=input;
    assert(case_integer(0)==42 && *cursor==';');
    source=cursor="-0x8000000000000000;";
    assert(case_integer(0)==INT64_MIN && *cursor==';');
    memset(input,'0',LARGE);
    strcpy(input+LARGE,"7f");
    source=cursor=input;
    skip_precision_zeros();
    assert(cursor==input+LARGE-1 && !strcmp(cursor,"07f"));
    source=cursor="0f";
    skip_precision_zeros();
    assert(cursor==source);
    source=cursor="7f";
    skip_precision_zeros();
    assert(cursor==source);
    source=saved_source; cursor=saved_cursor;
    free(input);
    puts("模式整數及精度前導零通過");
}

static void check_scope(void) {
    Names entry={.items=entries,.count=LARGE,.capacity=LARGE};
    Span expected[]={entries[0],entries[BOUNDARY-1],entries[BOUNDARY],
                     entries[BOUNDARY+1],entries[LARGE-1]};
    for(size_t i=0;i<sizeof expected/sizeof *expected;i++) append(&uninitialized,expected[i]);
    Names remaining=pending_after_scope(&entry);
    expect_order(remaining,expected,sizeof expected/sizeof *expected);
    expect_order(uninitialized,expected,sizeof expected/sizeof *expected);
    release_names(&remaining);
    release_names(&uninitialized);
}

static void check_join(void) {
    Names other={.items=entries,.count=BOUNDARY+1,.capacity=BOUNDARY+1};
    Names output={0};
    append(&output,entries[LARGE-1]);
    /* 第一臂退出：僅第一次清除，第二段仍保留第一段的義務。 */
    join_pending(&output,&other,0,1);
    expect_order(output,entries,BOUNDARY+1);
    /* 兩路皆可達：重複項不得再加入。 */
    Span overlap[]={entries[BOUNDARY],entries[LARGE-1]};
    Names second={.items=overlap,.count=2,.capacity=2};
    join_pending(&output,&second,0,0);
    assert(output.count==BOUNDARY+2);
    assert(output.items[BOUNDARY+1].p==entries[LARGE-1].p);
    /* 另一臂退出：不得引入其義務。 */
    join_pending(&output,&other,1,0);
    assert(output.count==BOUNDARY+2);
    /* 空輸入仍須清除已退出的目前路徑。 */
    Names empty={0};
    join_pending(&output,&empty,0,1);
    assert(output.count==0);
    append(&output,entries[0]);
    join_pending(&output,&other,1,1);
    assert(output.count==0);
    release_names(&output);
}

/* 同一資料表及同一工作負載比較原生 C 與重建單元。
   時間只記錄到 stderr，stdout 的命中數必須完全一致。 */
static void benchmark_membership(void) {
    const size_t sizes[]={1,64,1024,BOUNDARY,LARGE};
    const char *const labels[]={"first","middle","last","missing"};
    enum { TRIALS=3, QUERIES=64 };
#ifdef VOILES_LOCAL_RULES
    const char *implementation="voil";
#else
    const char *implementation="c";
#endif
    for(size_t k=0;k<sizeof sizes/sizeof *sizes;k++) {
        size_t count=sizes[k];
        Names table={.items=entries,.count=count,.capacity=count};
        char missing[24];
        Span tail=entries[count-1];
        memcpy(missing,tail.p,tail.n+1);
        missing[0]='x';
        Span queries[]={entries[0],entries[count/2],tail,{missing,tail.n}};
        for(size_t kind=0;kind<4;kind++) {
            for(int trial=0;trial<TRIALS;trial++) {
                volatile unsigned hits=0;
                clock_t start=clock();
                for(int i=0;i<QUERIES;i++) hits+=(unsigned)contains(&table,queries[kind]);
                clock_t end=clock();
                assert(hits==(kind==3 ? 0 : QUERIES));
                printf("%zu,%s,%d,%u\n",count,labels[kind],trial,hits);
                if(start!=(clock_t)-1 && end!=(clock_t)-1 && end>=start)
                    fprintf(stderr,"membership,%s,%zu,%s,%d,%d,%.3f\n",
                            implementation,count,labels[kind],trial,QUERIES,
                            1000000.0*(double)(end-start)/(double)CLOCKS_PER_SEC);
                else fprintf(stderr,"membership,%s,%zu,%s,%d,%d,unavailable\n",
                             implementation,count,labels[kind],trial,QUERIES);
            }
        }
    }
}
int main(int argc,char **argv) {
    file="pending-boundary";
    source=cursor="";
    for(size_t i=0;i<LARGE;i++) {
        int length=snprintf(spelling[i],sizeof spelling[i],"pending_%zu",i);
        assert(length>0 && (size_t)length<sizeof spelling[i]);
        entries[i]=(Span){spelling[i],(size_t)length};
    }
    if(argc==2 && !strcmp(argv[1],"--benchmark-membership")) {
        benchmark_membership();
        return 0;
    }
    if(argc==2 && !strncmp(argv[1],"quote-",6)) return quote_rejection(argv[1]);
    if(argc==2 && !strncmp(argv[1],"token-",6)) return token_rejection(argv[1]);
    if(argc==2 && !strncmp(argv[1],"span-",5)) return token_span_rejection(argv[1]);
    assert(argc==1);
    const size_t sizes[]={0,1,BOUNDARY-1,BOUNDARY,BOUNDARY+1,LARGE};
    for(size_t i=0;i<sizeof sizes/sizeof *sizes;i++) check_copy(sizes[i]);
    check_commit(BOUNDARY-1);
    check_commit(BOUNDARY);
    check_commit(BOUNDARY+1);
    check_field_commit();
    check_name_search();
    check_structured_names();
    check_call_edges();
    check_alias_prefix();
    check_method_boundaries();
    check_graph_passes();
    check_signature_passes();
    check_argument_mapping();
    check_membership_and_partials();
    check_argument_output();
    check_mixed_header(2049);
    check_mixed_header(2050);
    check_record_construction();
    check_record_layout();
    check_global_slots();
    check_shared_slots();
    check_delimiter_boundaries();
    check_quote_fraction();
    check_source_spans();
    check_trivia_boundaries();
    check_token_lookup();
    check_token_load();
    check_source_boundaries();
    check_final_source_scans();
    check_scope();
    check_join();
    puts("初始化分段邊界通過");
    return 0;
}
