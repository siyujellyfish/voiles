/* 直接驗證真實宿主與重建 voil 單元，不讓來源語句解析預算遮蔽集合邊界。 */
#include <assert.h>
#include <time.h>
#define main seed_unused_main
#include "seed.c"
#undef main

enum { BOUNDARY=8192, LARGE=2*BOUNDARY+1 };
static char spelling[LARGE][24];
static Span entries[LARGE];

#ifdef VOILES_LOCAL_RULES
/* 不配置超大表，直接驗證接近 SIZE_MAX 的段末、提前命中及機器重設。 */
typedef struct { size_t next, limit, calls, stop; } IndexProbe;
static int64_t probe_segment(SeedMachine *machine) {
    IndexProbe *q=machine->context;
    assert(!machine->steps && q->next<q->limit && q->limit-q->next<=BOUNDARY);
    seed_enter(machine,0);
    ++q->calls;
    if(q->stop && q->stop<=q->limit) {
        q->next=q->stop;
        return -7;
    }
    q->next=q->limit;
    return 0;
}
static void check_indexed_unit(void) {
    IndexProbe q={.next=SIZE_MAX-LARGE};
    SeedMachine initial={.context=&q};
    assert(!run_indexed_unit(probe_segment,initial,&q.next,&q.limit,q.next,BOUNDARY));
    assert(!q.calls);
    assert(!run_indexed_unit(probe_segment,initial,&q.next,&q.limit,SIZE_MAX,BOUNDARY));
    assert(q.calls==3 && q.next==SIZE_MAX && q.limit==SIZE_MAX);
    q=(IndexProbe){.next=42,.stop=42+BOUNDARY+1};
    assert(run_indexed_unit(probe_segment,initial,&q.next,&q.limit,SIZE_MAX,BOUNDARY)==-7);
    assert(q.calls==2 && q.next==q.stop && q.limit==42+2*BOUNDARY);
}
#endif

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
/* 呼叫端只給使用點。先以拼字決定可見槽位，再依該槽位的宣告身分查表。 */
static void check_visible_binding(void) {
    assert(!locals.count && !bool_vars.count && !bool_consts.count);
    char outer[]="shadow",inner[]="shadow",use[]="shadow";
    Span a={outer,6},b={inner,6},ref={use,6};
    Names members={0};
    append(&members,a);
    assert(!local_in(&members,ref));
    append(&locals,a);
    assert(local_in(&members,ref));
    for(size_t i=0;i<BOUNDARY;i++) append(&locals,entries[i]);
    assert(local_in(&members,ref));
    append(&locals,b);
    assert(!local_in(&members,ref));
    append(&members,b);
    assert(local_in(&members,ref));
    --members.count;
    --locals.count;
    assert(local_in(&members,ref));
    release_names(&locals);
    release_names(&members);

    assert(!bool_name(ref));
    append(&bool_consts,a);
    assert(bool_name(ref) && !local_allowed(WRITE_BOOL,ref));
    release_names(&bool_consts);
    append(&bool_vars,b);
    assert(bool_name(ref) && local_allowed(WRITE_BOOL,ref));
    release_names(&bool_vars);
    assert(!bool_name(ref));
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
    assert(binding_index(&table,target,LARGE-1,BY_NAME)==BOUNDARY);
    assert(binding_index(&table,target,BOUNDARY,BY_NAME)==SIZE_MAX);
    assert(binding_index(&table,target,0,BY_NAME)==SIZE_MAX);
    assert(declaration_index(&table,target)==LARGE-1);
    assert(declaration_index(&table,entries[BOUNDARY])==BOUNDARY);
    /* 同拼字但來源不同，正向身分查找不得沿用名稱的第一筆。 */
    assert(first_identity_scan(LARGE,target,names_reader,&table)==LARGE-1);
    assert(first_identity_scan(LARGE-1,target,names_reader,&table)==SIZE_MAX);
    assert(first_identity_scan(LARGE,entries[BOUNDARY],names_reader,&table)==BOUNDARY);
    assert(first_match_scan(LARGE,entries[BOUNDARY],names_reader,&table,after_index,&cutoff,1)==SIZE_MAX);
    assert(first_match_scan(LARGE,target,names_reader,&table,after_index,&cutoff,1)==LARGE-1);
    entries[LARGE-1]=saved;
    Span absent={"absent",6};
    assert(first_name_index(&table,absent)==SIZE_MAX);
    assert(binding_index(&table,absent,table.count,BY_NAME)==SIZE_MAX);
    Names empty={0};
    assert(first_name_index(&empty,target)==SIZE_MAX);
}

/* 反向搜尋以快照上限為準。相同拼字但不同宣告不可遮住目標事件。 */
/* 入口長度歸零，出口最後一筆才涉及外層。一般返回可略過，迴圈仍須檢查。 */
static void check_exit_changes(void) {
    assert(!node_changes.count && !locals.count && !loop_depth);
    append(&locals,entries[0]);
    for(size_t i=1;i<LARGE;i++) record_node_state(entries[i],1);
    record_node_state(entries[0],1);
    size_t end=node_changes.count;
    node_changes.count=0;
    Names kept={0};
    branch_changes(&kept,end,1);
    assert(!kept.count);
#ifdef VOILES_OWNERSHIP
    OwnershipQuery q={.scan=1,.end=end,.exits=1,.tracking=1,.changes=&kept};
    SeedMachine machine={.context=&q,.host=ownership_fact};
    assert(run_indexed_unit(voiles_ownership_entry,machine,&q.next,&q.limit,end,BOUNDARY)==SKIP_CHANGES);
    assert(!q.next && !kept.count);
#endif
    size_t floor=collection_move_floor;
    collection_move_floor=1;
    loop_depth=1;
    assert(ownership_rule((OwnershipQuery){.slot=0,.end=end,.exits=1,.tracking=1})==REJECT_CHANGE);
    collection_move_floor=0;
    branch_changes(&kept,end,1);
    assert(!kept.count);
    branch_changes(&kept,end,0);
    expect_order(kept,entries,1);
    assert(!node_changes.count && node_moved_at(entries[0],end));
    loop_depth=0;
    collection_move_floor=floor;
    release_names(&locals); release_names(&kept);
    free(node_changes.items);
    node_changes.items=NULL;
    node_changes.capacity=0;
    puts("提前返回略過整臂，迴圈仍檢查外層移交通過");
}

static void check_move_search(void) {
    assert(!node_changes.count);
    char copy[24];
    memcpy(copy,entries[0].p,entries[0].n+1);
    Span other={copy,entries[0].n};
    record_node_state(entries[0],1);
    for(size_t i=1;i<LARGE;i++) record_node_state(other,0);
    assert(node_moved(entries[0]) && !node_moved(other));
    assert(!node_moved_at(entries[0],0));
    assert(!node_moved(entries[1]));
    record_node_state(entries[0],0);
    assert(!node_moved(entries[0]) && node_moved_at(entries[0],LARGE));
    /* 模擬 else-if 先截回入口，再按舊上限收集合流前的移交。 */
    size_t end=node_changes.count;
    node_changes.count=1;
    assert(node_moved(entries[0]));
    assert(!node_moved_at(entries[0],end));
    assert(node_moved_at(entries[0],end-1));
    assert(!node_moved_at(other,end));
    /* 由末筆往回查，恢復事件剛好位於分段前後。不可再往前取舊的移交事件。 */
    node_changes.count=0;
    record_node_state(entries[0],1);
    record_node_state(entries[0],0);
    for(size_t i=0;i<LARGE;i++) record_node_state(other,1);
    const size_t gaps[]={0,BOUNDARY-1,BOUNDARY,BOUNDARY+1,LARGE-1,LARGE};
    for(size_t i=0;i<sizeof gaps/sizeof *gaps;i++) {
        assert(!node_moved_at(entries[0],2+gaps[i]));
        assert(node_moved_at(other,2+gaps[i])==(gaps[i]!=0));
    }
    assert(node_moved_at(entries[0],1));
    free(node_changes.items);
    node_changes.items=NULL;
    node_changes.count=node_changes.capacity=0;
}

#ifdef VOILES_BRANCHES
/* 直接測試合流階段。重複的單側事件只為施加步數壓力，避免產生
   五十萬個區域宣告；跨臂命中及各段邊界使用獨立的宣告。 */
static void check_branch_pass(int right) {
    assert(!locals.count && !node_changes.count);
    fill(&locals,6);
    BranchFrame b={0};
    Names *large=right ? &b.no : &b.yes;
    Names *small=right ? &b.yes : &b.no;
    for(size_t i=0;i<500001;i++) append(large,entries[0]);
    large->items[BOUNDARY-1]=entries[1];
    large->items[BOUNDARY]=entries[2];
    large->items[2*BOUNDARY]=entries[3];
    large->items[large->count-1]=entries[4];
    append(small,entries[4]);
    append(small,entries[5]);
    record_node_state(entries[4],1);
    record_node_state(entries[5],1);
    branch_action(&b,"join_left");
    assert(!b.pass && b.next==b.yes.count);
    branch_action(&b,"join_right");
    assert(!b.pass && b.next==b.no.count);
    for(size_t i=0;i<4;i++) assert(node_moved(entries[i]));
    assert(!node_moved(entries[4]) && node_moved(entries[5]));
    assert(node_changes.count==7);
    release_names(large);
    release_names(small);
    release_names(&locals);
    free(node_changes.items);
    node_changes.items=NULL;
    node_changes.count=node_changes.capacity=0;
}
#endif

#ifdef VOILES_LOOPS
/* 迴圈只檢查本輪新增的失效別名，命中後需保留第一筆可見宣告的位置。 */
static void check_loop_pass(void) {
    assert(!locals.count && !invalid_aliases.count);
    append(&locals,entries[0]);
    append(&invalid_aliases,entries[0]);
    for(size_t i=0;i<500001;i++) append(&invalid_aliases,entries[1]);
    const size_t positions[]={BOUNDARY,BOUNDARY+1,BOUNDARY+2,500001,500002};
    for(size_t i=0;i<sizeof positions/sizeof *positions;i++) {
        size_t at=positions[i];
        if(at<invalid_aliases.count) invalid_aliases.items[at]=entries[0];
        LoopFrame frame={.scan=1,.expired=1};
        SeedMachine machine={.context=&frame,.host=loop_host};
        int64_t result=run_indexed_unit(voiles_loops_entry,machine,&frame.expired,&frame.limit,invalid_aliases.count,BOUNDARY);
        if(at<invalid_aliases.count) {
            assert(result==-4 && frame.expired==at+1);
            invalid_aliases.items[at]=entries[1];
        } else assert(result==0 && frame.expired==invalid_aliases.count);
    }
    release_names(&invalid_aliases);
    release_names(&locals);
}
#endif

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

/* 固定表須保留稀疏遮罩，表內字串和來源只按跨度比對。 */
static void check_fixed_names(void) {
    const char *const reserved[]={
        "fn","const","var","share","if","else","return","true","false","struct",
        "async","while","for","import","and","or","not","is","none","break",
        "continue","try","except"
    };
    char buffer[96];
    for(size_t i=0;i<sizeof reserved/sizeof reserved[0];i++) {
        size_t n=strlen(reserved[i]);
        memcpy(buffer,reserved[i],n);
        buffer[n]='_';
        assert(keyword((Span){buffer,n}));
        assert(!keyword((Span){buffer,n+1}));
        buffer[n]='0';
        assert(!keyword((Span){buffer,n+1}));
        buffer[0]='Z';
        assert(!keyword((Span){buffer,n}));
    }
    const int masks[]={1,2,3,4,8};
    for(size_t j=0;j<sizeof masks/sizeof masks[0];j++) {
        int i=masks[j];
        size_t n=strlen(optional_types[i]);
        memcpy(buffer,optional_types[i],n);
        assert(optional_signature_mask((Span){buffer,n})==i);
        assert(!optional_signature_mask((Span){buffer,n-1}));
    }
    assert(!optional_signature_mask((Span){"Optional[int,str]",17}));
    assert(!optional_signature_mask((Span){0}) && !keyword((Span){0}));
    assert(!record_count);
    for(int i=1;i<RECORD_LIST_BASE;i++) {
        size_t n=strlen(collection_types[i]);
        assert(n+1<sizeof buffer);
        memcpy(buffer,collection_types[i],n);
        buffer[n]='x';
        assert(collection_type_kind((Span){buffer,n})==i);
        assert(!collection_type_kind((Span){buffer,n+1}));
    }
    SeedRecord shadow={.name={"list[int]",9}};
    records=&shadow; record_count=1;
    assert(collection_type_kind((Span){"list[int]",9})==RECORD_LIST_BASE);
    records=NULL; record_count=0;
    assert(!collection_type_kind((Span){0}));
#ifdef VOILES_LOCAL_RULES
    const char *sparse[]={NULL,"abc",NULL,"abc"};
    assert(fixed_name_id((Span){"abc",3},sparse,4)==2);
    assert(!fixed_name_id((Span){"xyz",3},sparse,4));
    assert(!fixed_name_id((Span){"abc",3},NULL,0));
#endif
    puts("固定關鍵字、Optional 遮罩及容器種類通過");
}

/* 預讀成功只取走型別，未識別時連開頭的空白也必須退回。 */
static void expect_collection_probe(const char *type,int expected) {
    char input[128];
    int n=snprintf(input,sizeof input," \r\n%s;next",type);
    assert(n>0 && (size_t)n<sizeof input);
    source=cursor=input;
    assert(scan_collection_type()==expected);
    assert(cursor==(expected ? strchr(input,';') : input));
    if(!expected) assert(!scan_collection_type() && cursor==input);
    source=cursor="";
}

static void check_collection_probes(void) {
    assert(!record_count && !qualified_module.n && !reading_imported_entry && !tokens);
    char prefix[96];
    for(int i=1;i<RECORD_LIST_BASE;i++) {
        const char *type=collection_types[i];
        size_t n=strlen(type);
        assert(n<sizeof prefix);
        expect_collection_probe(type,i);
        for(size_t j=0;j<n;j++) {
            memcpy(prefix,type,j);
            prefix[j]=0;
            expect_collection_probe(prefix,0);
        }
    }
    const char *invalid[]={"dict{float,int}","dict{int,bool","dict{str int}",
        "dict{int,list[int]}","list[list[bool]]","dict{bool,Optional[int]}",
        "list[Optional[int,int]]","list[Optional[float,int]]","list[list[Optional[int]]]",
        "list[Unknown]","dict{str,Unknown}","list[intx]","listx[int]","list[]","dict{}"};
    for(size_t j=0;j<sizeof invalid/sizeof *invalid;j++) expect_collection_probe(invalid[j],0);
    expect_collection_probe("dict { str , list [ int ] }",4);
    expect_collection_probe("list[ # 型別\n Optional[bool, int] ]",OPTIONAL_UNION_LIST);
    SeedRecord types[]={{.name={"Point",5}},{.name={"Color",5}}};
    records=types; record_count=2;
    qualified_module=(Span){"mod",3};
    expect_collection_probe("list[Color]",RECORD_LIST_BASE+1);
    expect_collection_probe("list[mod.Point]",RECORD_LIST_BASE);
    expect_collection_probe("list[mod.Missing]",0);
    reading_imported_entry=1;
    expect_collection_probe("list[Point]",0);
    expect_collection_probe("list[mod.Color]",RECORD_LIST_BASE+1);
    reading_imported_entry=0; qualified_module=(Span){0};
    records=NULL; record_count=0;
    source=cursor=" list[int]X";
    read_tokens("2 1 5\n5 5 6\n2 6 9\n5 9 10\n2 10 11\n9 11 11\n");
    assert(scan_collection_type()==1 && cursor==source+10);
    free(tokens); tokens=NULL; token_count=0;
    source=cursor="";
    puts("容器預讀、全部截斷位置、結構可見性與游標還原通過");
}

static void expect_signature_probe(const char *input,const char *expected) {
    source=cursor=input;
    Span t=scan_signature_type();
    if(expected) {
        assert(is(t,expected));
        assert(*cursor==';');
    } else assert(!t.n && cursor==source);
    source=cursor="";
}

/* 三張表各自續讀。錯誤同時存在時，維持成員、一般呼叫、布林呼叫的優先序。 */
static void check_module_ranges(void) {
    assert(!functions.count && !imported_symbols.count && !calls.count && !seed_bool_calls.count);
    Span valid=entries[0], missing=entries[1], empty={0};
    append(&functions,valid);
    for(size_t i=0;i<LARGE;i++) {
        append(&imported_symbols,valid);
        append(&calls,valid);
        append(&seed_bool_calls,valid);
    }
    assert(!module_rule(empty,empty));
    const size_t offsets[]={0,2047,2048,2049,4096,LARGE-1};
    for(size_t i=0;i<sizeof offsets/sizeof *offsets;i++) {
        size_t at=offsets[i];
        imported_symbols.items[at]=calls.items[at]=seed_bool_calls.items[at]=missing;
        assert(module_rule(empty,empty)==4);
        imported_symbols.items[at]=valid;
        assert(module_rule(empty,empty)==5);
        calls.items[at]=valid;
        assert(module_rule(empty,empty)==6);
        seed_bool_calls.items[at]=valid;
    }
    assert(!module_rule(empty,empty));
    release_names(&functions);
    release_names(&imported_symbols);
    release_names(&calls);
    release_names(&seed_bool_calls);
    puts("具名匯入及兩類呼叫獨立續讀與首錯順序通過");
}

static void release_one_signature(void) {
    assert(signature_count==1);
    release_names(&signatures[0].names);
    release_names(&signatures[0].types);
    free(signatures);
    signatures=NULL;
    signature_count=0;
    release_names(&source_function_names);
}

/* 直接掃描簽章，避免把全程產碼與大表查重成本算進續讀測試。 */
static void check_header_passes(void) {
    assert(!tokens && !signature_count && !signatures && !source_function_names.count);
    const char *saved_source=source,*saved_cursor=cursor;
    const size_t counts[]={2047,2048,2049,4097};
    for(size_t test=0;test<sizeof counts/sizeof *counts;test++) {
        size_t count=counts[test];
        size_t capacity=count*32+512;
        char *input=malloc(capacity);
        assert(input);
        strcpy(input,"fn wide(");
        size_t used=strlen(input);
        for(size_t i=0;i<count;i++) {
            int bytes=snprintf(input+used,capacity-used,"p%zu:int,",i);
            assert(bytes>0 && (size_t)bytes<capacity-used);
            used+=(size_t)bytes;
        }
        const char tail[]=" # keep\r\nvalue:Optional[bool,int])->list[Optional[str,int]]{return 1}\n";
        assert(used+sizeof tail<capacity);
        memcpy(input+used,tail,sizeof tail);
        source=cursor=input;
        scan_scalar_signatures();
        assert(cursor==source && signature_count==1 && source_function_names.count==1);
        SeedSignature *sig=signatures;
        assert(is(sig->function,"wide") && sig->names.count==count+1 && sig->types.count==count+1);
        assert(is(sig->names.items[0],"p0") && is(sig->names.items[count],"value"));
        assert(is(sig->types.items[count-1],"int") && is(sig->types.items[count],"Optional[int,bool]"));
        assert(is(sig->result,"list[Optional[int,str]]"));
        release_one_signature();
        /* 最後一個形參不合法時，丟棄整個未完成簽章，再找到下一個合法函式。 */
        strcpy(input+used,"bad:Optional[int,str])->int{return 0}\nfn last(n:int)->int{return n}");
        source=cursor=input;
        scan_scalar_signatures();
        assert(cursor==source && signature_count==1 && source_function_names.count==2);
        assert(is(signatures[0].function,"last") && signatures[0].names.count==1);
        release_one_signature();
        free(input);
    }

    /* 無參數 int 保留在一般解析路徑，只登記名稱。整檔超過舊版單次機器預算。 */
    const size_t count=65537,capacity=count*40+128;
    char *input=malloc(capacity);
    assert(input);
    size_t used=0;
    for(size_t i=0;i<count;i++) {
        int bytes=snprintf(input+used,capacity-used,"fn h%zu()->int{return 0}\n",i);
        assert(bytes>0 && (size_t)bytes<capacity-used);
        used+=(size_t)bytes;
    }
    strcpy(input+used,"fn tail(n:dict{str,bool})->Optional[int]{return 0}");
    source=cursor=input;
    scan_scalar_signatures();
    assert(cursor==source && source_function_names.count==count+1);
    assert(is(source_function_names.items[0],"h0") && is(source_function_names.items[count-1],"h65536"));
    assert(is(source_function_names.items[count],"tail") && signature_count==1);
    assert(is(signatures[0].function,"tail") && is(signatures[0].types.items[0],"dict{str,bool}"));
    assert(is(signatures[0].result,"Optional[int]"));
    release_one_signature();
    free(input);
    source=saved_source;
    cursor=saved_cursor;
    puts("頂層與形參獨立續讀、失敗復原及複合簽章通過");
}

static void check_signature_probes(void) {
    char input[128];
    for(int mask=1;mask<=8;mask++) {
        if(!optional_types[mask]) continue;
        const char *type=optional_types[mask];
        int n=snprintf(input,sizeof input," \r\n%s;next",type);
        assert(n>0 && (size_t)n<sizeof input);
        expect_signature_probe(input,type);
        char *end=strchr(input,';');
        assert(end);
        while(end>input) {
            *--end=0;
            expect_signature_probe(input,NULL);
        }
    }
    expect_signature_probe(" Optional [bool, int];","Optional[int,bool]");
    expect_signature_probe("Optional[int,str];",NULL);
    expect_signature_probe("Optional[bool,str];",NULL);
    expect_signature_probe("Optional[int,bool,str];",NULL);
    expect_signature_probe("Optional[float,int];",NULL);
    expect_signature_probe("Optional[str,str];",NULL);
    expect_signature_probe("Optional[];",NULL);
    expect_signature_probe("Optional[bool,];",NULL);
    expect_signature_probe("OptionalX[int];",NULL);
    expect_signature_probe(" \r\n # 註解\n Opt;",NULL);
    expect_signature_probe(" \r\n # 註解\n list[bool;",NULL);
    expect_signature_probe(" \r\n # 註解\n Optional[int,];",NULL);
    expect_signature_probe(" \r\n # 註解\n dict{str,bool};","dict{str,bool}");
    expect_signature_probe("list[Optional[int,str]];","list[Optional[int,str]]");
    expect_signature_probe("dict{str,Optional[bool,str]};","dict{str,Optional[bool,str]}");
    expect_signature_probe("list[Optional[str,bool,int]];","list[Optional[int,bool,str]]");
    expect_signature_probe("list[Optional[int,int]];",NULL);
    /* 固定清單與字典的表格編號不能當成結構索引，失敗不得消耗任何前綴。 */
    for(int kind=1;kind<RECORD_LIST_BASE;kind++) {
        const char *type=collection_types[kind];
        int n=snprintf(input,sizeof input,"\t # probe\r\n %s;",type);
        assert(n>0 && (size_t)n<sizeof input);
        expect_signature_probe(input,type);
        while(n>1) {
            input[n-2]=0;
            expect_signature_probe(input,NULL);
            --n;
        }
    }
    SeedRecord types[]={{.name={"Point",5}},{.name={"Color",5}}};
    records=types;
    record_count=2;
    qualified_module=(Span){"model",5};
    expect_signature_probe(" list[Point];","Point");
    expect_signature_probe("list[model.Color];","Color");
    expect_signature_probe("list[model.Missing];",NULL);
    reading_imported_entry=1;
    expect_signature_probe("list[Color];",NULL);
    expect_signature_probe("list[model.Point];","Point");
    reading_imported_entry=0;
    qualified_module=(Span){0};
    records=NULL;
    record_count=0;
    puts("Optional 簽章、候選順序與容器預讀分流通過");
}

#ifdef VOILES_BORROWS
/* 同一來源與目標下，同時核對拒絕順序及實際寫入的移交事件。 */
static void check_access_events(Span n,int actual,int target) {
    for(int mode=COPY_OPTIONAL;mode<=MOVE_RETURN;mode++) {
        for(unsigned flags=0;flags<16;flags++) {
            int moved=!!(flags&1), borrowed=!!(flags&2);
            node_changes.count=0;
            if(moved) record_node_state(n,1);
            borrowed_nodes.count=0;
            if(borrowed) append(&borrowed_nodes,n);
            collection_move_floor=!!(flags&4);
            nesting=2; scope_base[1].ints=!!(flags&8);
            int expected=0;
            if(moved) expected=1;
            else if(mode==COPY_OPTIONAL) {
                if((actual&~target) || (actual&4)) expected=5;
            } else if(actual!=target || borrowed) expected=5;
            else if(mode==MOVE_DECLARATION && (flags&4)) expected=4;
            else if(mode==MOVE_ARGUMENT && (flags&8)) expected=4;
            CollectionAccess q={0,mode,target};
            SeedMachine machine={.context=&q,.host=collection_fact};
            assert(voiles_collection_entry(&machine)==expected);
            int changed=!expected && mode!=COPY_OPTIONAL;
            assert(node_changes.count==(size_t)(moved+changed));
            assert(node_moved(n)==(moved || changed));
        }
    }
    scope_base[1].ints=nesting=collection_move_floor=0;
    borrowed_nodes.count=node_changes.count=0;
}
#endif

/* 內層可暫時遮住外層容器。離域後依宣告身分還原原先的種類。 */
static void check_collection_shadow(void) {
    assert(!locals.count && !collection_bindings.count && !collection_kinds);
    char outer[]="same",inner[]="same",use[]="same";
    Span a={outer,4},b={inner,4},ref={use,4};
    assert(!collection_kind(ref));
    append(&locals,a);
    register_collection(a,STR_OPTIONAL_UNION_DICT);
    assert(collection_kind(ref)==STR_OPTIONAL_UNION_DICT);
    append(&locals,b);
    assert(!collection_kind(ref));
    register_collection(b,OPTIONAL_BOOL_LIST);
    assert(collection_kind(ref)==OPTIONAL_BOOL_LIST);
    --locals.count;
    assert(collection_kind(ref)==STR_OPTIONAL_UNION_DICT);
    release_names(&locals);
    assert(!collection_kind(ref));
    release_names(&collection_bindings);
    free(collection_kinds);
    collection_kinds=NULL;
}

/* 同名內層可暫時遮住外層 Optional。離開後不可合併兩次宣告的候選。 */
static void check_optional_shadow(void) {
    char outer[]="value", inner[]="value", use[]="value";
    Span a={outer,5},b={inner,5},read={use,5};
    assert(!locals.count && !optional_ints.count && !optional_mask(read));
    append(&locals,a);
    register_optional(a,5);
    assert(optional_mask(read)==5);
    append(&locals,b);
    assert(!optional_int_name(read) && !optional_mask(read));
    register_optional(b,8);
    assert(optional_mask(read)==8);
    assert(optional_mask_at(0)==5 && optional_mask_at(1)==8);
#ifdef VOILES_BORROWS
    /* 外層的存取已經綁定，不能套用同名內層的候選或借用狀態。 */
    CollectionAccess q={0,READ_OPTIONAL,1};
    SeedMachine machine={.context=&q,.host=collection_fact};
    assert(voiles_collection_entry(&machine)==0);
    q.target=8;
    assert(voiles_collection_entry(&machine)==5);
    append(&borrowed_nodes,b);
    q=(CollectionAccess){1,MOVE_RETURN,8};
    assert(voiles_collection_entry(&machine)==5 && !node_changes.count);
    q=(CollectionAccess){0,MOVE_RETURN,5};
    assert(voiles_collection_entry(&machine)==0 && node_moved(a) && !node_moved(b));
    assert(readable_optional(read,8));
    restore_optional(0);
    assert(!node_moved(a) && node_changes.count==2);
    release_names(&borrowed_nodes);
    free(node_changes.items);
    node_changes.items=NULL;
    node_changes.count=node_changes.capacity=0;
#endif
    --locals.count;
    assert(optional_mask(read)==5);
    release_names(&locals);
    assert(!optional_mask(read));
    release_names(&optional_ints);
    release_names(&optional_integer_values);
    release_names(&optional_boolean_values);
    release_names(&optional_strings);
    release_names(&optional_decimals);
}

static void check_optional_masks(void) {
    assert(!locals.count && !node_changes.count && !borrowed_nodes.count);
    assert(!nesting && !collection_move_floor && !scope_base[1].ints);
    Span n=entries[0];
    append(&locals,n);
    for(int actual=0;actual<16;actual++) {
        register_optional(n,actual);
        assert(optional_mask(n)==actual);
        expect_order(optional_ints,&n,1);
        expect_order(optional_integer_values,&n,!!(actual&1));
        expect_order(optional_boolean_values,&n,!!(actual&2));
        expect_order(optional_strings,&n,!!(actual&4));
        expect_order(optional_decimals,&n,!!(actual&8));
        for(int target=0;target<16;target++) {
            for(int imported=0;imported<=1;imported++)
                assert(optional_call_allowed(actual,target,imported)==
                       (actual && !(actual&~target) && !imported));
            assert(readable_optional(n,target)==(!target || (actual&target)));
            record_node_state(n,1);
            assert(!readable_optional(n,target));
            node_changes.count=0;
#ifdef VOILES_BORROWS
            check_access_events(n,actual,target);
#endif
        }
        optional_ints.count=optional_integer_values.count=optional_boolean_values.count=0;
        optional_strings.count=optional_decimals.count=0;
    }
    release_names(&optional_ints);
    release_names(&optional_integer_values);
    release_names(&optional_boolean_values);
    release_names(&optional_strings);
    release_names(&optional_decimals);
    release_names(&borrowed_nodes);
    release_names(&locals);
    free(node_changes.items); node_changes.items=NULL; node_changes.capacity=0;
    puts("Optional 讀取與回傳遮罩、匯入限制及移交狀態通過");
}

/* 比對讀取、寫入、一般移交及多參數實參的優先序。拒絕時不得提前消耗後綴。 */
static void check_collection_moves(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    int saved_nodes=uses_nodes,saved_text=uses_text;
    assert(!locals.count && !collection_bindings.count && !node_changes.count);
    assert(!mutable_slots.count && !selections.count && !borrowed_nodes.count && !collection_move_floor);
    Span n=entries[0];
    append(&locals,n);
    register_collection(n,1);
    const int modes[]={READ_COLLECTION,WRITE_COLLECTION,MOVE_COLLECTION,COLLECTION_ARGUMENT};
    for(size_t i=0;i<sizeof modes/sizeof *modes;i++) {
        int mode=modes[i];
        for(unsigned flags=0;flags<128;flags++) {
            int present=!!(flags&1), moved=!!(flags&2), writable=!!(flags&16);
            collection_bindings.count=present;
            node_changes.count=selections.count=borrowed_nodes.count=mutable_slots.count=0;
            if(moved) record_node_state(n,1);
            if(flags&4) append(&selections,n);
            if(flags&8) append(&borrowed_nodes,n);
            if(writable) append(&mutable_slots,n);
            collection_move_floor=!!(flags&32);
            int target=flags&64 ? BOOL_LIST : 1;
            int expected=0;
            if(!present || moved) expected=1;
            else if(mode!=READ_COLLECTION && (flags&12)) expected=2;
            else if(mode==WRITE_COLLECTION && !writable) expected=3;
            else if(mode==MOVE_COLLECTION || mode==COLLECTION_ARGUMENT) {
                if(collection_move_floor) expected=4;
                else if(target!=1) expected=5;
            }
            source=cursor=" # 註解\r\n .move ( )!";
            assert(collection_access_result(0,mode,target)==expected);
            int changed=!expected && (mode==MOVE_COLLECTION || mode==COLLECTION_ARGUMENT);
            assert(node_changes.count==(size_t)(moved+changed));
            assert(node_moved(n)==(moved || changed));
            assert(changed ? !strcmp(cursor,"!") : cursor==source);
            if(changed) {
                assert(collection_access_result(0,mode,target)==1);
                assert(node_changes.count==1 && !strcmp(cursor,"!"));
            }
        }
    }
    collection_move_floor=node_changes.count=0;
    release_names(&locals); release_names(&collection_bindings);
    release_names(&mutable_slots); release_names(&selections); release_names(&borrowed_nodes);
    free(collection_kinds); collection_kinds=NULL;
    free(node_changes.items); node_changes.items=NULL; node_changes.capacity=0;
    uses_nodes=saved_nodes; uses_text=saved_text;
    source=saved_source; cursor=saved_cursor;
    puts("容器存取、移交順序及失敗狀態 512 組通過");
}

static void check_collection_sites(void) {
    const int uses[]={READ_COLLECTION,WRITE_COLLECTION,MOVE_COLLECTION,COLLECTION_ARGUMENT,OPTIONAL_DIAGNOSTIC};
    int saved_program=program_diagnostics,saved_single=single_source_io;
    const char *saved_return=return_site,*saved_last=last_emitted_site;
    const char *input="return x";
    for(size_t i=0;i<sizeof uses/sizeof *uses;i++) {
        int use=uses[i];
        for(int result=1;result<=5;result++) {
            for(unsigned flags=0;flags<32;flags++) {
                program_diagnostics=!!(flags&1); single_source_io=!!(flags&2);
                return_site=flags&4 ? input : NULL;
                last_emitted_site=flags&8 ? return_site : input+7;
                int declaration=!!(flags&16), expected=0;
                if((flags&3)==1) {
                    if(use==OPTIONAL_DIAGNOSTIC) expected=declaration ? 3 : 0;
                    else if(result==1 || (use==COLLECTION_ARGUMENT && result==5))
                        expected=(flags&12)==12;
                    else if(use==WRITE_COLLECTION && (result==2 || result==3)) expected=2;
                    else if(declaration && (result==2 || result==4)) expected=3;
                }
                assert(collection_error_site((CollectionError){result,use,declaration})==expected);
            }
        }
    }
    program_diagnostics=saved_program; single_source_io=saved_single;
    return_site=saved_return; last_emitted_site=saved_last;
    /* 未登錄、全部內建型別與兩個不同的結構清單編號。 */
    for(int result=0;result<=RECORD_LIST_BASE+1;result++)
        for(int kind=1;kind<=RECORD_LIST_BASE+1;kind++)
            for(int flags=0;flags<4;flags++)
                assert(collection_call_allowed(result,kind,flags&1,!!(flags&2))==
                       (result==kind && flags!=1));
    puts("容器診斷位置 800 組與函式回傳型別 3248 組通過");
}

static void unchanged_move(void) {
    assert(!node_changes.count);
}

static int move_rejection(const char *kind) {
    source="return\r\n  x.move()";
    int mode=MOVE_COLLECTION,target=1;
    const char *declaration=NULL;
    program_diagnostics=1;
    if(!strcmp(kind,"move-end")) source="return\r\n  x.move(";
    else if(!strcmp(kind,"move-name")) source="return\r\n  x.copy()";
    else if(!strcmp(kind,"move-open")) source="return\r\n  x.move!";
    else if(!strcmp(kind,"move-dot")) source="return\r\n  x!";
    else if(!strcmp(kind,"move-arg")) { mode=COLLECTION_ARGUMENT; source="return\r\n  x)"; }
    else if(!strcmp(kind,"move-kind")) target=BOOL_LIST;
    else if(!strcmp(kind,"move-return")) {
        mode=COLLECTION_ARGUMENT; target=BOOL_LIST;
        last_emitted_site=return_site=source;
    } else if(!strcmp(kind,"move-floor")) {
        declaration=source; collection_move_floor=1; target=BOOL_LIST;
    } else if(!strcmp(kind,"move-write")) mode=WRITE_COLLECTION;
    else if(!strcmp(kind,"move-borrow")) { declaration=source; collection_move_floor=1; }
    else if(strcmp(kind,"move-optional")) return 2;
    cursor=source+10;
    Span n=name();
    append(&locals,n); register_collection(n,1);
    if(!strcmp(kind,"move-borrow")) append(&borrowed_nodes,n);
    assert(!atexit(unchanged_move));
    if(!strcmp(kind,"move-optional")) candidate_diagnostic(5,source);
    (void)checked_collection_slot(n,mode,target,declaration);
    return 99;
}

static int collection_rejection(const char *kind) {
    SeedRecord types[]={{.name={"Point",5}},{.name={"Text",4},.owns_text=1}};
    records=types; record_count=2;
    qualified_module=(Span){"mod",3};
    if(!strcmp(kind,"type-private")) source="list[mod._Hidden]";
    else if(!strcmp(kind,"type-owned")) source="list[Text]";
    else if(!strcmp(kind,"type-dot")) source="list[mod Point]";
    else if(!strcmp(kind,"type-close")) source="list[Point";
    else abort();
    cursor=source;
    (void)scan_collection_type();
    return 2;
}

/* 驗證呼叫圖反向邊、未命中目標及別名前綴最大值。 */
static void check_call_edges(void) {
    assert(!functions.count && !call_checks.count);
    fill(&functions,2);
    call_checks.items=calloc(LARGE,sizeof *call_checks.items);
    assert(call_checks.items);
    call_checks.count=call_checks.capacity=LARGE;
    CallNode nodes[2]={0};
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
            assert(edge==j+1 && call_checks.items[j].callee==slot);
            edge=call_checks.items[j].next;
        }
        assert(!edge);
        nodes[0].queued=slot;
        graph.front=0; graph.back=1;
        size_t seen=0;
        while(next_incoming(&graph)) {
            assert(graph.current<LARGE && graph.current!=BOUNDARY && graph.current%2==slot);
            if(!seen) assert(graph.current==LARGE-1-slot);
            ++seen;
        }
        assert(seen==BOUNDARY && graph.current==slot && graph.front==1);
        assert(!nodes[slot].incoming);
    }
    assert(call_checks.items[BOUNDARY].callee==SIZE_MAX);
    free(call_checks.items);
    memset(&call_checks,0,sizeof call_checks);
    release_names(&functions);
}
/* 跨三段保留宣告身分及最後讀取位置。移交只淘汰同一持有者仍在作用域內的借用。 */
/* 持有者已離域，原槽位被另一個同名宣告重用。查找、讀取、再借與移交均不得改指新值。 */
static int reject_stale_owner(const char *kind) {
    char spelling_copy[]="owner";
    append(&locals,(Span){spelling_copy,5});
    append(&locals,entries[0]);
    append(&text_locals,entries[0]);
    append(&aliases,entries[0]);
    append(&owners,(Span){"owner",5});
    last_alias_read=calloc(1,sizeof *last_alias_read);
    assert(last_alias_read);
    if(!strcmp(kind,"owner-slot")) (void)owner_slot(1);
    else if(!strcmp(kind,"owner-read")) (void)text_id(entries[0]);
    else if(!strcmp(kind,"owner-borrow")) (void)borrow_source(1,0);
    else if(!strcmp(kind,"owner-move")) transfer_text(1);
    else return 2;
    return 99;
}

static void check_imported_owners(void) {
    assert(!reading_imported_entry && !imported_text_count && !shared_text.count);
    assert(!locals.count && !imported_aliases.count && !imported_symbols.count);
    const size_t positions[]={0,BOUNDARY-1,BOUNDARY,LARGE-1};
    fill(&shared_text,LARGE);
    fill(&imported_symbols,LARGE);
    fill(&imported_aliases,LARGE);
    imported_text_count=LARGE;
    for(size_t i=0;i<sizeof positions/sizeof *positions;i++) {
        size_t k=positions[i];
        Span alias=entries[k];
        assert(imported_text_slot(alias)==SIZE_MAX);
        reading_imported_entry=1;
        imported_text_count=k;
        assert(imported_text_slot(alias)==SIZE_MAX);
        imported_text_count=k+1;
        assert(imported_text_slot(alias)==k && text_name(alias) && text_id(alias)==k);
        char local[24];
        memcpy(local,alias.p,alias.n+1);
        Span shadow={local,alias.n};
        append(&locals,shadow);
        assert(imported_text_slot(alias)==SIZE_MAX && !text_name(alias));
        append(&text_locals,shadow);
        assert(text_name(alias) && text_id(alias)==0);
        locals.count=text_locals.count=0;
        assert(text_id(alias)==k);
        reading_imported_entry=0;
    }
    imported_text_count=0;
    release_names(&locals); release_names(&text_locals); release_names(&shared_text);
    release_names(&imported_aliases); release_names(&imported_symbols);
    puts("匯入字串持有者、可見前綴、同名遮蔽及離域還原通過");
}

static void check_text_ownership(void) {
    assert(!locals.count && !aliases.count && !owners.count && !invalid_aliases.count);
    assert(!parameters.count && !consuming.count && !functions.count && !node_changes.count);
    FILE *saved=out;
    size_t moves=restricted_moves, calls_before=parsed_calls;
    out=tmpfile();
    assert(out);
    Span owner={"owner",5}, other={"other",5};
    char shadow[]="owner";
    Span hidden={shadow,5};
    append(&locals,owner);
    append(&locals,hidden);
    append(&locals,other);
    append(&text_locals,owner);
    append(&text_locals,hidden);
    append(&text_locals,other);
    append(&mutable_slots,owner);
    append(&parameters,owner);
    append(&functions,entries[1]);
    fill(&aliases,LARGE);
    for(size_t i=0;i<LARGE;i++) append(&owners,other);
    owners.items[0]=owner; /* 此別名已離開作用域。 */
    owners.items[BOUNDARY-1]=owner;
    owners.items[BOUNDARY]=hidden;
    owners.items[LARGE-1]=owner;
    last_alias_read=calloc(LARGE,sizeof *last_alias_read);
    assert(last_alias_read);
    const size_t positions[]={BOUNDARY-1,BOUNDARY,LARGE-1};
    for(size_t i=0;i<3;i++) {
        Span alias=entries[positions[i]];
        append(&locals,alias);
        append(&text_locals,alias);
        parsed_calls=11+i;
        assert(owner_slot(3+i)==(i==1 ? 1 : 0));
        assert(text_id(alias)==(i==1 ? 1 : 0));
        assert(last_alias_read[positions[i]]==parsed_calls);
        assert(borrow_source(3+i,0)<0);
    }
    assert(text_id(owner)==1 && borrow_source(0,1)==0 && borrow_source(1,1)<0);
    assert(!visit_borrows(0,SHARED_BORROW) && visit_borrows(0,MUTABLE_BORROW));
    append(&mutable_slots,entries[LARGE-1]);
    assert(visit_borrows(0,SHARED_BORROW));
    assert(!nesting);
    nesting=2;
    scope_base[1].ints=locals.count;
    scope_base[1].node_moves=node_changes.count;
    scope_base[1].pending_text=0;
    transfer_text(0);
    expect_order(consuming,functions.items,1);
    assert(restricted_moves==moves && scope_base[1].pending_text==1);
    assert(node_moved(owner) && !node_moved(hidden));
    assert(ftell(out)==(long)strlen("take(&local_0)"));
    rewind(out);
    char result[32];
    assert(fgets(result,sizeof result,out) && !strcmp(result,"take(&local_0)"));
    Span expired[]={entries[BOUNDARY-1],entries[LARGE-1],entries[BOUNDARY]};
    expect_order(invalid_aliases,expired,2);
    assert(!visit_borrows(0,MUTABLE_BORROW) && visit_borrows(1,MUTABLE_BORROW));
    restore_text(0);
    restore_text(0);
    assert(!node_moved(owner) && node_changes.count==2 && restricted_moves==moves);
    assert(!scope_base[1].pending_text);
    scope_base[1].ints=nesting=0;
    invalidate_borrows(0);
    expect_order(invalid_aliases,expired,2);
    assert(text_id(entries[BOUNDARY])==1);
    assert(!visit_borrows(SIZE_MAX,AWAIT_BORROW));
    expect_order(invalid_aliases,expired,3);
    assert(invalidations[0].reason==OWNER_EDIT && invalidations[1].reason==OWNER_EDIT);
    assert(invalidations[2].reason==DIRECT_AWAIT);
    assert(last_alias_read[BOUNDARY-1]==11 && last_alias_read[BOUNDARY]==13 && last_alias_read[LARGE-1]==13);
    fclose(out);
    out=saved;
    parsed_calls=calls_before;
    restricted_moves=moves;
    release_names(&aliases); release_names(&owners); release_names(&invalid_aliases);
    release_names(&locals); release_names(&text_locals); release_names(&mutable_slots);
    release_names(&parameters); release_names(&consuming); release_names(&functions);
    free(node_changes.items); node_changes.items=NULL; node_changes.capacity=node_changes.count=0;
    free(last_alias_read); last_alias_read=NULL;
    free(invalidations); invalidations=NULL;
    puts("跨段字串讀取、同名遮蔽、別名失效、參數移交及重綁通過");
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
/* 直接等待時還沒有借用。間接等待前隔著多段同步呼叫，只查當時已宣告的前綴。 */
static void check_indirect_reads(void) {
    assert(!functions.count && !async_functions.count && !call_checks.count && !last_alias_read);
    const size_t direct=2047, indirect=4096, count=indirect+2;
    fill(&functions,3);
    append(&async_functions,entries[1]);
    call_checks.items=calloc(count,sizeof *call_checks.items);
    last_alias_read=calloc(LARGE,sizeof *last_alias_read);
    assert(call_checks.items && last_alias_read);
    call_checks.count=call_checks.capacity=count;
    for(size_t i=0;i<count;i++) {
        call_checks.items[i]=(CallCheck){.caller=SIZE_MAX,.target=entries[2],
            .alias_limit=i<=direct ? 0 : i<indirect ? BOUNDARY : i==indirect ? LARGE-1 : LARGE};
    }
    call_checks.items[direct]=(CallCheck){.caller=0,.target=entries[1],.awaited=1};
    call_checks.items[indirect].target=entries[0];
    last_alias_read[LARGE-1]=count;
    for(int scenario=0;scenario<5;scenario++) {
        CallNode nodes[3]={0};
        CallGraph g={.nodes=nodes,.node_count=3};
        last_alias_read[BOUNDARY]=indirect+(scenario==1);
        last_alias_read[LARGE-2]=indirect+(scenario==2);
        call_checks.items[indirect].active_view=scenario==3;
        call_checks.items[indirect].alias_limit=scenario==4 ? LARGE : LARGE-1;
        build_call_edges(&g);
        int result=check_graph(&g);
        assert(result==(scenario ? 3 : 0));
        if(scenario) assert(g.current==indirect);
        assert(nodes[0].waits && !nodes[1].waits && !nodes[2].waits && g.back==1);
#ifdef VOILES_CALL_CHECKS
        if(scenario==3) assert(!g.aliases_seen);
#endif
    }
    free(last_alias_read); last_alias_read=NULL;
    free(call_checks.items); memset(&call_checks,0,sizeof call_checks);
    release_names(&async_functions); release_names(&functions);
    puts("跨段間接等待、後續讀取及別名宣告上限通過");
}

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
        CallNode nodes[2]={0};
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
/* 只有最後一個呼叫者直接等待。逐筆傳回開頭後，回邊不得重複入列。
   每筆反向邊與每次出列各算一個事件。 */
static void check_growing_queue(size_t count) {
    fill(&functions,count+1);
    append(&async_functions,entries[count]);
    CallGraph graph={.nodes=calloc(count+1,sizeof(CallNode)),.node_count=count+1};
    call_checks.items=calloc(count+1,sizeof *call_checks.items);
    assert(graph.nodes && call_checks.items);
    call_checks.count=call_checks.capacity=count+1;
    for(size_t i=0;i<count;i++) {
        call_checks.items[i]=(CallCheck){.caller=i,.target=entries[i+1],.awaited=i+1==count};
    }
    call_checks.items[count]=(CallCheck){.caller=count-1,.target=entries[0],.active_view=1};
    build_call_edges(&graph);
    assert(check_graph(&graph)==3 && graph.current==count);
    assert(graph.front==count && graph.back==count);
    for(size_t i=0;i<count;i++) {
        assert(graph.nodes[i].waits && !graph.nodes[i].incoming);
        assert(graph.nodes[i].queued==count-1-i);
    }
    assert(!graph.nodes[count].waits);
#ifdef VOILES_CALL_CHECKS
    assert(!graph.queue.paused && graph.queue.remaining==2047-(2*count-1)%2048);
#endif
    free(graph.nodes);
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

/* 與前一組共同檢查 8 階段的 9 種失敗及模組旗標，精確覆蓋段末和下一段。 */
static void check_signature_order(void) {
    const size_t sizes[]={0,1,2047,2048,2049,4096,4097};
    const Span main_name={"main",4},named={"value",5},type={"int",3};
    assert(!functions.count && !calls.count && !list_functions.count && !unary_calls.count);
    assert(verify_signatures()==7);
    for(size_t k=0;k<sizeof sizes/sizeof sizes[0];k++) {
        size_t count=sizes[k];
        append(&functions,entries[0]);
        append(&list_functions,entries[1]);
        for(size_t i=0;i<count;i++) append(&calls,entries[0]);
        assert(verify_signatures()==-1);
        if(count) {
            calls.items[0]=entries[2];
            calls.items[count-1]=entries[1];
            assert(verify_signatures()==8);
            calls.items[count-1]=entries[2];
            assert(verify_signatures()==9);
            calls.items[0]=calls.items[count-1]=entries[0];
        }
        release_names(&list_functions);
        assert(verify_signatures()==7);
        append(&functions,main_name);
        assert(verify_signatures()==0);
        release_names(&functions);
        release_names(&calls);
    }
    append(&functions,main_name);
    append(&functions,entries[0]);
    append(&unary_functions,entries[0]);
    append(&parameters,named);
    append(&parameter_types,type);
    append(&decimal_functions,entries[0]);
    append(&calls,entries[0]);
    append(&nullary_calls,entries[0]);
    for(size_t i=0;i<2049;i++) {
        append(&unary_calls,entries[0]);
        append(&named_arguments,named);
        append(&argument_types,type);
    }
    unary_calls.items[2048]=entries[1];
    assert(verify_signatures()==3);
    unary_calls.items[2048]=entries[0];
    named_arguments.items[2048]=entries[2];
    argument_types.items[2048]=(Span){"bool",4};
    assert(verify_signatures()==4);
    int saved_rust=rust;
    rust=1;
    assert(verify_signatures()==5);
    rust=saved_rust;
    named_arguments.items[2048]=named;
    assert(verify_signatures()==5);
    argument_types.items[2048]=type;
    assert(verify_signatures()==6);
    release_names(&decimal_functions);
    assert(verify_signatures()==3);
    release_names(&nullary_calls);
    assert(verify_signatures()==0);
    release_names(&functions);
    release_names(&unary_functions);
    release_names(&parameters);
    release_names(&parameter_types);
    release_names(&calls);
    release_names(&unary_calls);
    release_names(&named_arguments);
    release_names(&argument_types);
    puts("簽章驗證次序、空表及模組跨段通過");
}

/* 沒有單一等號時，呼叫端須能從略過空白及註解之前重新解析原式。 */
static void check_argument_labels(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    const char *plain[]={"", "  ", " 42", " x", " x==1", " x # 註解\r\n ==1",
                         "x!=1", "x.move()", "x(1)", " \"x=1\"", "# x=\r\n+1"};
    assert(!tokens);
    for(size_t i=0;i<sizeof plain/sizeof *plain;i++) {
        source=cursor=plain[i];
        assert(!argument_label().n && cursor==source);
    }
    char *input=malloc(LARGE+64);
    assert(input);
    memset(input,' ',LARGE);
    strcpy(input+LARGE,"item # 註解\r\n ==42");
    source=cursor=input;
    assert(!argument_label().n && cursor==source);
    strcpy(input+LARGE,"item # 註解\r\n =42");
    Span label=argument_label();
    assert(label.p==input+LARGE && is(label,"item") && !strcmp(cursor,"42"));
    free(input);
    /* 等號各占一個精簡記號。倒退後再次查詢不得命中後方的記號。 */
    source=cursor=" x ==1";
    read_tokens("2 1 2\n5 3 4\n5 4 5\n3 5 6\n9 6 6\n");
    assert(!argument_label().n && cursor==source);
    assert(is(name(),"x") && take("==") && !strcmp(cursor,"1"));
    free(tokens); tokens=NULL; token_count=0;
    source=saved_source; cursor=saved_cursor;
}

/* 探測只讀呼叫的外形。成功、失敗及精簡記號回退都必須保留原游標。 */
static void check_node_call_probe(void) {
    assert(!tokens && !signature_count && !signatures);
    const char *saved_source=source,*saved_cursor=cursor;
    Span saved_module=qualified_module;
    SeedSignature table[]={
        {.function={"opt",3},.result={"Optional[int]",13}},
        {.function={"make",4},.result={"list[int]",9}}
    };
    signatures=table;
    signature_count=sizeof table/sizeof *table;
    qualified_module=(Span){"mod",3};
    const struct { const char *input; int call,optional; } cases[]={
        {"",0,0},{"[42]",0,0},{"opt",0,0},{"opt.move()",0,0},
        {"opt # 說明\r\n (42)",1,1},{"make()",1,0},{"missing()",1,0},
        {"mod.make()",1,0},{"mod # 說明\r\n . make (",1,0},
        {"mod._hide()",1,0},{"mod.make",0,0},{"other.make()",0,0}
    };
    for(size_t i=0;i<sizeof cases/sizeof *cases;i++) {
        source=cursor=cases[i].input;
        assert(at_collection_call()==cases[i].call && cursor==source);
        assert(at_optional_call()==cases[i].optional && cursor==source);
        assert(at_collection_call()==cases[i].call && cursor==source);
    }
    source=cursor=" mod.make()";
    read_tokens("2 1 4\n5 4 5\n2 5 9\n5 9 10\n5 10 11\n9 11 11\n");
    assert(at_collection_call() && cursor==source);
    assert(!at_optional_call() && cursor==source);
    assert(is(name(),"mod") && take(".") && is(name(),"make") && take("(") && take(")"));
    free(tokens); tokens=NULL; token_count=0;
    source=cursor=" opt()";
    read_tokens("2 1 4\n5 4 5\n5 5 6\n9 6 6\n");
    assert(at_optional_call() && cursor==source);
    assert(at_collection_call() && cursor==source);
    assert(is(name(),"opt") && take("(") && take(")"));
    free(tokens); tokens=NULL; token_count=0;
    qualified_module=saved_module;
    signatures=NULL; signature_count=0;
    source=saved_source; cursor=saved_cursor;
    puts("容器與 Optional 呼叫預讀、模組限定及記號回退通過");
}

/* 標準名稱的結果分類不消耗來源。只有預讀呼叫時才要求左括號。 */
static void check_standard_probe(void) {
    assert(!tokens && !source_function_names.count && !imported_aliases.count);
    const char *saved_source=source,*saved_cursor=cursor;
    int visible=public_cli,single=single_source_io,host=host_imported;
    Names defined=source_function_names,aliases=imported_aliases;
    Span word={"arg",3};
    source=cursor=" arg # 參數\r\n (0)";
    for(unsigned bits=0;bits<32;bits++) {
        public_cli=!!(bits&1);
        single_source_io=!!(bits&2);
        host_imported=!!(bits&4);
        source_function_names=(Names){&word,!!(bits&8),1};
        imported_aliases=(Names){&word,!!(bits&16),1};
        enum StandardResult expected=bits==1 ? STANDARD_TEXT : NOT_STANDARD;
        assert(standard_result(word)==expected && cursor==source);
        assert(standard_call_ahead()==expected && cursor==source);
    }
    source_function_names=defined; imported_aliases=aliases;
    public_cli=1; single_source_io=host_imported=0;
    const struct { const char *input; enum StandardResult result; } cases[]={
        {"",NOT_STANDARD},{"arg",NOT_STANDARD},{"arg.move()",NOT_STANDARD},
        {"arg0(",NOT_STANDARD},{"arg (",STANDARD_TEXT},{"argc()",STANDARD_INT},
        {"read_bytes # 檔名\n (",STANDARD_BYTES},{"process_run(",STANDARD_INT}
    };
    for(size_t i=0;i<sizeof cases/sizeof *cases;i++) {
        source=cursor=cases[i].input;
        assert(standard_call_ahead()==cases[i].result && cursor==source);
    }
    source=cursor=" arg(0)";
    read_tokens("2 1 4\n5 4 5\n3 5 6\n5 6 7\n9 7 7\n");
    assert(standard_call_ahead()==STANDARD_TEXT && cursor==source);
    assert(standard_call_ahead()==STANDARD_TEXT && cursor==source);
    assert(is(name(),"arg") && take("(") && take("0") && take(")"));
    free(tokens); tokens=NULL; token_count=0;
    public_cli=visible; single_source_io=single; host_imported=host;
    source=saved_source; cursor=saved_cursor;
    puts("標準名稱遮蔽、呼叫預讀與精簡記號回退通過");
}

static void check_argument_orders(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    Span names[]={{"a",1},{"b",1},{"c",1}};
    SeedSignature sig={.names={.items=names,.count=3,.capacity=3}};
    const char *args[]={"a=42"," b # 註解\r\n=42","c=42","z=42"," a==42","42"};
    /* 檢查超過尾端與 SIZE_MAX，位置失敗須優先於具名順序，且不得存取 given。 */
    const size_t positions[]={0,1,2,3,SIZE_MAX};
    for(size_t p=0;p<sizeof positions/sizeof *positions;p++) for(int named=0;named<2;named++)
    for(unsigned mask=0;mask<8;mask++) for(size_t i=0;i<sizeof args/sizeof *args;i++) {
        unsigned char given[3];
        for(size_t k=0;k<3;k++) given[k]=(mask>>k)&1;
        ArgumentOrder order={.signature=&sig,.given=given,.named=named};
        source=cursor=args[i];
        size_t pos=positions[p], slot=pos, target=i<3 ? i : pos;
        int expected=i==3 || target>=3 ? 1 : i>=4 && named ? 2 : given[target] ? 3 : 0;
        assert(resolve_argument(&order,&slot)==expected);
        assert(slot==(expected ? pos : target));
        assert(order.named==(named || (!expected && i<3)));
        assert(i<4 ? !strcmp(cursor,"42") : cursor==source);
        for(size_t k=0;k<3;k++)
            assert(given[k]==(((mask>>k)&1) || (!expected && k==target)));
    }
    source=saved_source; cursor=saved_cursor;
    puts("具名引數、等號回退及 480 組提交狀態通過");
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

/* 同時核對簽章分類、來源型別重讀、持有者身分及不含布林的槽位。 */
static void check_node_header(const char *type,const char *spelling,int mask,int kind) {
    Span node={type,strlen(type)};
    Span names[]={{"ok",2},{"x",1},{"n",1}};
    Span types[]={{"bool",4},node,{"int",3}};
    SeedSignature sig={.function={"f",1},.scalar=1,.result=node,
        .names={.items=names,.count=3,.capacity=3},.types={.items=types,.count=3,.capacity=3}};
    char input[256];
    int length=snprintf(input,sizeof input,"(ok:bool,x:%s,n:int,)->\r\n%s",spelling,spelling);
    assert(length>0 && (size_t)length<sizeof input);
    assert(node_signature_type(node)==1 && !locals.count && !bool_consts.count);
    out=tmpfile();
    assert(out);
    uses_nodes=uses_text=0;
    source=cursor=input;
    scalar_declaration(&sig,0,input);
    assert(!*cursor && optional_result==mask && collection_result==kind);
    assert(bool_consts.count==1 && is(bool_consts.items[0],"ok"));
    assert(locals.count==2 && is(locals.items[0],"x") && is(locals.items[1],"n"));
    assert(optional_mask(locals.items[0])==mask && declared_collection(locals.items[0])==kind);
    assert(uses_nodes && uses_text);
    const char expected[]="static Node *v_f(SeedMachine *s, unsigned depth, int64_t b_ok, "
        "Node *argument_0, int64_t local_1) {\nseed_enter(s, depth);\nAUTO_NODE local_0=argument_0;\n";
    rewind(out);
    char code[sizeof expected];
    assert(fread(code,1,sizeof code,out)==sizeof expected-1 && !memcmp(code,expected,sizeof expected-1));
    assert(!ferror(out) && !fclose(out));
    locals.count=bool_consts.count=collection_bindings.count=0;
    optional_ints.count=optional_integer_values.count=optional_boolean_values.count=0;
    optional_strings.count=optional_decimals.count=0;
    optional_result=collection_result=uses_nodes=uses_text=0;
    source=cursor="";
}

static void check_node_headers(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    int saved_nodes=uses_nodes,saved_text=uses_text;
    FILE *saved_out=out;
    assert(!records && !record_count && !optional_result && !collection_result);
    assert(!node_signature_type((Span){"int",3}) && !node_signature_type((Span){"str",3}));
    for(int mask=1;mask<=8;mask++) {
        if(optional_types[mask]) check_node_header(optional_types[mask],
            mask==3 ? "Optional[bool, int]" : optional_types[mask],mask,0);
    }
    for(int k=1;k<RECORD_LIST_BASE;k++) check_node_header(collection_types[k],collection_types[k],0,k);
    SeedRecord types[]={{.name={"Point",5}},{.name={"Color",5}}};
    records=types; record_count=2;
    check_node_header("Point","list[Point]",0,RECORD_LIST_BASE);
    check_node_header("Color","list[Color]",0,RECORD_LIST_BASE+1);
    records=NULL; record_count=0;
    release_names(&locals); release_names(&bool_consts); release_names(&collection_bindings);
    free(collection_kinds); collection_kinds=NULL;
    release_names(&optional_ints); release_names(&optional_integer_values);
    release_names(&optional_boolean_values); release_names(&optional_strings); release_names(&optional_decimals);
    out=saved_out; source=saved_source; cursor=saved_cursor;
    uses_nodes=saved_nodes; uses_text=saved_text;
    puts("33 種資源形參與返回簽章重讀、槽位及初始化產碼通過");
}

static void unchanged_header(void) {
    assert(!optional_ints.count && !collection_bindings.count && !locals.count);
    assert(!uses_nodes && !uses_text && !ftell(out));
#ifdef VOILES_FUNCTION_HEADERS
    assert(!optional_result && !collection_result);
#endif
}

/* 刻意讓預掃描簽章與來源相異，驗證同類異型也不得登錄或輸出。 */
static int reject_header(const char *kind) {
    Span x={"x",1}, opt={"Optional[int]",13}, list={"list[int]",9};
    SeedSignature sig={.function={"f",1},.scalar=1,.result={"int",3}};
    if(!strcmp(kind,"header-opt")) source="(x:\r\nOptional[bool])->int";
    else if(!strcmp(kind,"header-prefix")) source="(x:\r\nlist[int])->int";
    else if(!strcmp(kind,"header-list")) source="(x:\r\nlist[bool])->int";
    else if(!strcmp(kind,"header-ret-opt")) source="()->\r\nOptional[int,bool]";
    else if(!strcmp(kind,"header-ret-list")) source="()->\r\ndict{str,int}";
    else if(!strcmp(kind,"header-incomplete")) source="()->\r\nlist[int";
    else return 2;
    if(source[1]=='x') {
        append(&sig.names,x);
        append(&sig.types,!strcmp(kind,"header-list") ? list : opt);
    } else sig.result=!strcmp(kind,"header-ret-opt") ? opt : list;
    cursor=source;
    out=tmpfile();
    assert(out && !atexit(unchanged_header));
    scalar_declaration(&sig,0,source);
    return 99;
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

/* 前 2047 個實參只借用 y，段末才第一次借用 x。下一段可再讀 x，不可移交。 */
static void check_text_arguments(int conflict) {
    const size_t count=2049;
    SeedSignature sig={.function={"wide",4},.result={"int",3},
                       .names={.items=entries,.count=count,.capacity=count}};
    const char *saved_source=source,*saved_cursor=cursor;
    FILE *saved_out=out;
    assert(!locals.count && !text_locals.count && !call_depth);
    Span x={"x",1}, y={"y",1};
    append(&locals,x); append(&locals,y);
    append(&text_locals,x); append(&text_locals,y);
    char input[2048*2+16];
    for(size_t i=0;i<count;i++) {
        append(&sig.types,(Span){"str",3});
        if(i==count-1) break;
        input[2*i]=i==2047 ? 'x' : 'y';
        input[2*i+1]=',';
    }
    strcpy(input+4096,conflict ? "\r\nx.move())" : "\r\nx)");
    source=cursor=input;
    out=tmpfile();
    assert(out);
    multi_call(&sig);
    assert(!conflict && !*cursor && !call_depth && !node_changes.count);
    rewind(out);
    char line[100];
    assert(fgets(line,sizeof line,out) && !strcmp(line,"({\n"));
    for(size_t i=0;i<count;i++) {
        char expected[100];
        snprintf(expected,sizeof expected,"AUTO_TEXT arg_%zu=retain(local_%d);\n",i,i<2047);
        assert(fgets(line,sizeof line,out) && !strcmp(line,expected));
    }
    int ch;
    while((ch=fgetc(out))!=EOF) assert(putchar(ch)!=EOF);
    assert(!ferror(out) && !fclose(out));
    release_names(&sig.types); release_names(&locals); release_names(&text_locals);
    out=saved_out; source=saved_source; cursor=saved_cursor;
    puts("跨段字串實參借用與形參順序通過");
}

static int reject_call_argument(const char *kind) {
    if(!strcmp(kind,"arg-borrow")) {
        check_text_arguments(1);
        return 99;
    }
    if(!strcmp(kind,"arg-true")) source="return\r\ntrue)";
    else if(!strcmp(kind,"arg-false")) source="return\r\nfalse)";
    else return 2;
    SeedSignature sig={.function={"f",1},.scalar=1,.result={"int",3}};
    append(&sig.names,entries[0]);
    append(&sig.types,(Span){"Optional[int]",13});
    program_diagnostics=1;
    return_site=last_emitted_site=source;
    cursor=source+8;
    out=tmpfile();
    assert(out);
    multi_call(&sig);
    return 99;
}

static void unpublished_header(void) {
    assert(!ftell(out));
#ifdef VOILES_FUNCTION_HEADERS
    assert(!signature_count && !signatures);
#endif
}

static int reject_mixed_header(const char *kind) {
    Span first={0};
    if(!strcmp(kind,"mixed-record")) {
        first=(Span){"Point",5};
        source=",n:int)->int";
    } else if(!strcmp(kind,"mixed-repeat")) source=",n:int,\r\nx:str)->int";
    else if(!strcmp(kind,"mixed-type")) source=",n:int,\r\ny:bool)->int";
    else if(!strcmp(kind,"mixed-result")) source=",n:str)->\r\nfloat";
    else return 2;
    cursor=source;
    out=tmpfile();
    assert(out && !atexit(unpublished_header));
    multi_signature((Span){"f",1},(Span){"x",1},first);
    return 99;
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

/* 型別、借用、已移交、缺欄依序檢查。兩個同名來源的狀態不可互相污染。 */
static void check_record_move_order(void) {
    assert(!records && !record_count && !record_bindings.count && !binding_types.count);
    assert(!locals.count && !borrowed_nodes.count && !node_changes.count && !partials && !partial_count);
    char first[]="row",second[]="row";
    Span names[]={{first,3},{second,3}};
    SeedRecord types[]={{.name=entries[0]},{.name=entries[1]}};
    records=types;
    record_count=2;
    Partial state[2]={{.owner=names[0]},{.owner=names[1]}};
    partials=state;
    partial_count=2;
    for(size_t id=0;id<2;id++) {
        append(&locals,names[id]);
        append(&record_bindings,names[id]);
        append(&binding_types,types[0].name);
    }
    for(size_t id=0;id<2;id++) {
        for(unsigned flags=0;flags<16;flags++) {
            Span n=names[id];
            borrowed_nodes.count=node_changes.count=state[id].pending.count=0;
            if(flags&2) append(&borrowed_nodes,n);
            if(flags&4) record_node_state(n,1);
            if(flags&8) append(&state[id].pending,entries[2]);
            RecordQuery q={.op=MOVE_RECORD,.type=&types[flags&1],.id=id};
            int expected=(flags&1) ? 3 : (flags&2) ? 4 : (flags&4) ? 8 : (flags&8) ? 9 : 0;
            assert(record_rule(q)==expected);
            assert(!record_rule((RecordQuery){.op=MOVE_RECORD,.type=types,.id=1-id}));
            assert(node_changes.count==!!(flags&4));
        }
        release_names(&state[id].pending);
    }
    records=NULL;
    partials=NULL;
    record_count=partial_count=0;
    release_names(&record_bindings); release_names(&binding_types);
    release_names(&locals); release_names(&borrowed_nodes);
    free(node_changes.items);
    node_changes.items=NULL;
    node_changes.count=node_changes.capacity=0;
    puts("結構移交優先序、同名宣告與缺欄隔離 32 組通過");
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

/* 外層兩次跨段，欄位在外層段尾再跨段。原型碰到特殊清單要跳過，
   同一段及下一段的形參和回傳型別都不得沿用上一筆的狀態。 */
static void check_output_batches(void) {
    const size_t count=4097;
    assert(!functions.count && !list_functions.count && !text_results.count);
    assert(!unary_functions.count && !parameter_types.count && !decimal_functions.count);
    assert(!record_count && !records && !signature_count);
    write_prototypes();
    fill(&functions,count);
    append(&list_functions,entries[2047]);
    append(&text_results,entries[2048]);
    append(&decimal_functions,entries[4095]);
    append(&unary_functions,entries[0]);
    append(&parameter_types,(Span){"str",3});
    append(&unary_functions,entries[2048]);
    append(&parameter_types,(Span){"list[int]",9});
    append(&unary_functions,entries[4096]);
    append(&parameter_types,(Span){"int",3});
    write_prototypes();
    release_names(&functions);
    release_names(&list_functions);
    release_names(&text_results);
    release_names(&decimal_functions);
    release_names(&unary_functions);
    release_names(&parameter_types);

    FILE *stream=tmpfile();
    assert(stream);
    emit_record_types(stream);
    records=calloc(count,sizeof *records);
    assert(records);
    record_count=count;
    const size_t selected[]={0,2047,2048,4095,4096};
    for(size_t i=0;i<sizeof selected/sizeof selected[0];i++) {
        SeedRecord *r=&records[selected[i]];
        size_t fields=selected[i]==2047 ? 2049 : 1;
        r->fields=(Names){.items=entries,.count=fields,.capacity=fields};
        for(size_t j=0;j<fields;j++) {
            int text=(i%2==1 || i==4) && (j==0 || j==2048);
            append(&r->types,text?(Span){"str",3}:(Span){"int",3});
            r->owns_text|=text;
        }
    }
    emit_record_types(stream);
    assert(!fflush(stream));
    rewind(stream);
    int byte;
    while((byte=fgetc(stream))!=EOF) assert(putchar(byte)!=EOF);
    assert(!ferror(stream) && !fclose(stream));
    for(size_t i=0;i<sizeof selected/sizeof selected[0];i++)
        release_names(&records[selected[i]].types);
    free(records);
    records=NULL;
    record_count=0;
    puts("跨段原型與多結構清理產碼比對完成");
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

    /* 事件恰好填滿整段後，下一段可只有註解錯誤或檔尾。 */
    char boundary[4104];
    for(size_t n=2047;n<=2049;n++) {
        memset(boundary,'+',n);
        strcpy(boundary+n,"\r\n\"\"\"");
        source=cursor=boundary;
        stream=tmpfile();
        assert(stream && collect_single_delimiters(stream)==1);
        rewind(stream);
        check_delimiter_line(stream,2,"多行註解缺少結束標記");
        assert(fgetc(stream)==EOF && !ferror(stream) && !fclose(stream));
        boundary[n]=0;
        cursor=source;
        stream=tmpfile();
        assert(stream && !collect_single_delimiters(stream) && cursor==source+n);
        assert(!fclose(stream));
    }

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

/* 以初代公開契約核對缺符號、條件賦值及拒絕後的換行重掃。 */
static void check_source_policy(void) {
    DiagnosticSite saved=diagnostic;
    int pub=public_cli,single=single_source_io,host=host_imported,old_rust=rust;
    const char *old_condition=condition_site,*old_source=source,*old_cursor=cursor;
    const char *symbols[]={")",",","to_int","[","]","to_int2","(","="};
    const char *reasons[]={"原錯誤","語法錯誤: 原訊息","無效容器常值","字典常值重複"};
    const char input[]="fn main()->int{var x:int=1 return 0}";
    const char other[]="fn main()->int{var x:int=1 return 0}";
    assert(!tokens);
    source=cursor=input;
    for(unsigned bits=0;bits<32;bits++) {
        public_cli=!!(bits&1);
        single_source_io=!!(bits&2);
        host_imported=!!(bits&4);
        rust=!!(bits&8);
        condition_site=(bits&16) ? input : NULL;
        assert(condition_assignment()==((bits&19)==17));
        for(size_t i=0;i<4;i++) {
            const char *site=input;
            const char *reason=separator_error(bits&16 ? other : input,&site,reasons[i]);
            if(bits==1 && !i) {
                assert(site==strstr(input,"return") && strstr(reason,"語句之間必須換行"));
            } else assert(reason==reasons[i] && site==input);
            assert(cursor==input && !tokens);
        }
        for(int role=VALUE_OTHER;role<=VALUE_APPEND;role++) {
            diagnostic.role=(ValueRole)role;
            for(size_t i=0;i<sizeof symbols/sizeof *symbols;i++) {
                int general=role==VALUE_TEXT || role==VALUE_TEXT_RESULT ||
                            role==VALUE_RECORD_RESULT || role==VALUE_UPPER;
                int special=(bits&7)==1 && ((role==VALUE_RETURN && i<4) ||
                                             (role==VALUE_TEXT_ASSIGN && i==3));
                assert(expected_value(symbols[i])==(general || special));
            }
        }
    }
    public_cli=pub; single_source_io=single; host_imported=host; rust=old_rust;
    diagnostic=saved; condition_site=old_condition;
    source=old_source; cursor=old_cursor;
}

/* 比對從來源起點重算的位置，涵蓋跨段 CRLF、回查、換檔及邊界。 */
static void check_position_policy(void) {
    const char *old=source;
    static char text[16400],other[16400];
    memset(text,'a',sizeof text-1);
    memset(other,'b',sizeof other-1);
    text[511]='\r'; text[512]='\n'; text[8191]='\r'; text[8192]='\n';
    other[512]='\r'; other[8192]='\n';
    const size_t offsets[]={0,511,512,513,514,1025,1026,512,1,8191,8192,8193,16399,8192,8192,0};
    for(int pass=0;pass<3;pass++) {
        source=pass==1 ? other : text;
        for(size_t i=0;i<sizeof offsets/sizeof *offsets;i++) {
            size_t line,column;
            const char *site=source+offsets[i];
            voiles_position(source,site,&line,&column);
            SitePosition got=emitted_position(site);
            assert(got.at==site && got.line==line && got.column==column);
        }
    }
    source=old;
}

static void check_token_prefix(void) {
    const char *old=source,*saved=cursor;
    assert(!tokens && !token_count);
    SeedToken rows[]={{0,7,2},{8,10,1},{11,12,5},{12,13,5},{14,16,6},{16,16,9}};
    for(int compact=0;compact<=1;compact++) {
        tokens=compact ? rows : NULL;
        token_count=compact ? 6 : 0;
        source=cursor="return2 if == ->";
        assert(!starts("return") && cursor==source);
        assert(take("return2") && cursor==source+7);
        assert(starts("if") && cursor==source+7);
        assert(take("if") && take("==") && cursor==source+13);
        if(compact) assert(!starts("-") && cursor==source+13);
        assert(take("->") && cursor==source+16);
    }
    tokens=NULL; token_count=0; source=old; cursor=saved;
}

/* 對每個用途組合全部五個流程旗標及四個診斷條件。 */
static void check_message_selection(void) {
    int saved_public=public_cli,saved_host=host_imported;
    unsigned saved_depth=loop_depth;
    int saved_program=program_diagnostics,saved_single=single_source_io;
    const char *input="original";
    size_t count=0;
    for(int role=VALUE_OTHER;role<=VALUE_APPEND;role++) {
        for(unsigned bits=0;bits<512;bits++) {
            DiagnosticSite site={.role=(ValueRole)role,.object_result=!!(bits&1),
                .text_result=!!(bits&2),.typed_signature=!!(bits&4),
                .control_flow=!!(bits&8),.typed_local=!!(bits&16)};
            program_diagnostics=!!(bits&32);
            single_source_io=!!(bits&64);
            if(bits&128) site.origin=(SourceSpan){"origin",input,{input,1}};
            if(bits&256) site.field_error="field";
            int ready=(bits&224)==160;
            int flow=!(bits&1) && (bits&30);
            int varied=role==VALUE_RETURN || role==VALUE_TEXT ||
                       role==VALUE_SCALAR || role==VALUE_ASSIGN || role==VALUE_TEXT_ASSIGN || role==VALUE_REPLACE;
            assert(flow_diagnostic(site)==flow && statement_ready(site)==ready);
            const char *expected=NULL;
            if(ready && site.field_error) expected=site.field_error;
            else if(ready && role!=VALUE_OTHER) {
                expected=flow && varied ? value_messages[role].flow : value_messages[role].plain;
                assert(expected);
            }
            assert(value_message(site)==expected);
            if(bits&1) site.pattern.token.p=input;
            public_cli=!!(bits&2);
            host_imported=!!(bits&4);
            assert(pattern_failure(site)==(role==VALUE_SCALAR && (bits&1)));
            assert(rejection_kind(site)==((bits&6)==2 ? (role==VALUE_RETURN ? 2 : 1) : 0));
            ++count;
        }
    }
    program_diagnostics=saved_program;
    single_source_io=saved_single;
#ifdef VOILES_DIAGNOSTIC
    const char *words[]={"break","continue","breakfast","continue_","continue2"};
    for(unsigned bits=0;bits<8;bits++) {
        public_cli=!!(bits&1);
        single_source_io=!!(bits&2);
        loop_depth=bits&4;
        for(size_t i=0;i<sizeof words/sizeof *words;i++) {
            DiagnosticSite d={.origin.token={words[i],strlen(words[i])}};
            assert(diagnostic_choice(d,QUERY_KIND)==(bits==1 && i<2 ? 3 : 0));
        }
    }
#endif
    public_cli=saved_public;
    host_imported=saved_host;
    loop_depth=saved_depth;
    single_source_io=saved_single;
    printf("診斷用途與流程選擇 %zu 組通過\n",count);
}

static void check_read_diagnostics(void) {
    const char *saved_source=source,*saved_cursor=cursor,*saved_return=return_site,*saved_last=last_emitted_site;
    int saved_program=program_diagnostics,saved_single=single_source_io;
    DiagnosticSite saved=diagnostic;
    assert(!delayed_names.count && !delayed_sites.count && !tokens && !rust && !host_imported && !public_cli);
    Span n=entries[0];
    const char *input="var x:int\nreturn x";
    append(&delayed_names,n);
    append(&delayed_sites,(Span){input,0});
    append(&delayed_names,n);
    append(&delayed_sites,(Span){input+4,0});
    for(unsigned bits=0;bits<128;bits++) {
        single_source_io=!!(bits&1);
        program_diagnostics=!!(bits&2);
        diagnostic=(DiagnosticSite){.control_flow=!!(bits&4),.object_result=!!(bits&8)};
        if(bits&16) diagnostic.origin.token.p=input;
        return_site=bits&32 ? input+10 : NULL;
        last_emitted_site=return_site;
        const char *delayed=NULL;
        int expected=0;
        if(single_source_io) expected=1;
        else if(program_diagnostics) {
            if((bits&16) && (!(bits&4) || (bits&8)) && (bits&64)) expected=2;
            else if(return_site) expected=3;
        }
        assert(pending_diagnostic(bits&64 ? n : entries[1],&delayed)==expected);
        assert(delayed==(expected==2 ? input+4 : NULL));
    }
    release_names(&delayed_names); release_names(&delayed_sites);
    program_diagnostics=1;
    single_source_io=0;
    const char *words[]={"return x","if(x)","try{","while(x)","with x","for x","return0","if_","trying",
                         "while2","within","fork","_return","match(x)","!",""};
    for(size_t i=0;i<sizeof words/sizeof *words;i++) {
        source=cursor=words[i];
        last_emitted_site=NULL;
        diagnostic=(DiagnosticSite){.field_error="old"};
        statement_site();
        assert(cursor==source && diagnostic.origin.token.p==source && !diagnostic.field_error);
        assert(diagnostic.role==(i==0 ? VALUE_RETURN : VALUE_OTHER));
        assert(diagnostic.control_flow==(i>0 && i<6));
        diagnostic.field_error="keep";
        statement_site();
        assert(diagnostic.field_error && !strcmp(diagnostic.field_error,"keep"));
    }
    source=saved_source; cursor=saved_cursor; return_site=saved_return; last_emitted_site=saved_last;
    program_diagnostics=saved_program; single_source_io=saved_single; diagnostic=saved;
    puts("未初始化診斷優先序 128 組與語句首字 16 組通過");
}

static int diagnostic_rejection(const char *kind) {
    const char *input="a\r\n  original";
    DiagnosticSite site={.role=VALUE_RETURN,.control_flow=1,
                         .origin={"origin.voil",input,{input+5,8}}};
    program_diagnostics=1;
    file="current.voil"; source="here\n!"; cursor=source+5;
    if(!strcmp(kind,"site-field")) site.field_error="欄位錯誤";
    else if(!strcmp(kind,"site-flow")) site.typed_local=1;
    else if(!strcmp(kind,"site-plain")) site.object_result=1;
    else if(!strcmp(kind,"site-single")) single_source_io=1;
    else if(!strcmp(kind,"site-missing")) site.origin.token.p=NULL;
    else if(!strcmp(kind,"site-statement")) statement_error(site,"語句錯誤");
    else if(!strncmp(kind,"site-read-",10)) {
        Span n={cursor,1};
        append(&uninitialized,n);
        append(&delayed_names,n);
        append(&delayed_sites,(Span){source+1,0});
        diagnostic=site;
        last_emitted_site=return_site=source+2;
        if(!strcmp(kind,"site-read-single")) single_source_io=1;
        else if(!strcmp(kind,"site-read-declared")) diagnostic.control_flow=0;
        else if(!strcmp(kind,"site-read-fallback")) last_emitted_site=NULL;
        else if(strcmp(kind,"site-read-return")) return 2;
        require_initialized(n);
        return 99;
    } else if(!strcmp(kind,"site-condition")) {
        condition_site=source+1;
        reject_condition_type();
        return 99;
    } else if(!strcmp(kind,"site-conflict")) {
        last_emitted_site=source+3;
        text_conflict();
    } else if(!strcmp(kind,"site-edit") || !strcmp(kind,"site-await")) {
        append_invalidation(entries[0],(Invalidation){site.origin,!strcmp(kind,"site-edit") ? OWNER_EDIT : DIRECT_AWAIT});
        report_expired_alias(0,"借用已失效");
    }
    else return 2;
    value_failure_at(site,"原始錯誤");
    return 99;
}

/* 路徑使用獨立串流，逐位驗證八進位，涵蓋每個非零位元組。 */
static void check_site_paths(void) {
    const size_t sizes[]={0,1,255,2047,2048,2049,LARGE};
    char *input=malloc(LARGE+1);
    assert(input);
    for(size_t k=0;k<sizeof sizes/sizeof sizes[0];k++) {
        size_t count=sizes[k];
        for(size_t i=0;i<count;i++) input[i]=(char)(i%255+1);
        input[count]=0;
        FILE *stream=tmpfile();
        assert(stream);
        emit_site_path(stream,input);
        assert(!fflush(stream));
        rewind(stream);
        for(size_t i=0;i<count;i++) {
            unsigned byte=(unsigned char)input[i];
            assert(fgetc(stream)=='\\');
            assert(fgetc(stream)=='0'+(int)(byte>>6));
            assert(fgetc(stream)=='0'+(int)((byte>>3)&7));
            assert(fgetc(stream)=='0'+(int)(byte&7));
        }
        assert(fgetc(stream)==EOF && !ferror(stream) && !fclose(stream));
    }
    free(input);
    puts("來源路徑八進位逐位元組通過");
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
#ifdef VOILES_DIAGNOSTIC
    /* 段末前後逐一核對跳脫位元組。無效跳脫須停在該位元組，包括 NUL。 */
    for(size_t prefix=2047;prefix<=2049;prefix++) {
        memset(input,'a',prefix);
        input[prefix]='\\';
        input[prefix+2]='"';
        input[prefix+3]=0;
        for(int c=0;c<=255;c++) {
            input[prefix+1]=(char)c;
            source=cursor=input;
            int valid=c && strchr("nrt\\\"",c)!=NULL;
            assert(scan_quoted_mode(0,1)==(valid ? 1 : 4));
            assert(cursor==input+prefix+1+valid);
        }
    }
#endif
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
        cursor=input;
        assert(scan_source_trivia_mode(1)==0 && cursor==input+used+2);
        strcpy(input+used,"\r\n value");
        cursor=input;
        assert(scan_source_trivia()==1 && cursor==input+used+3);
        cursor=input;
        assert(scan_source_trivia_mode(1)==1 && cursor==input+used);
        strcpy(input+used," \t\"\"\"broken");
        cursor=input;
        assert(scan_source_trivia()==-1 && cursor==input+used+2);
        cursor=input;
        assert(scan_source_trivia_mode(1)==-1 && cursor==input+used+2);
        used=0;
        for(size_t i=0;i<n;i++) {
            memcpy(input+used,line,sizeof line-1);
            used+=sizeof line-1;
        }
        strcpy(input+used,"# EOF");
        cursor=input;
        assert(scan_source_trivia()==(n!=0) && cursor==input+used+5);
        cursor=input;
        assert(scan_source_trivia_mode(1)==(n!=0) && cursor==input+(n ? sizeof line-3 : 5));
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

#ifdef VOILES_DIAGNOSTIC
/* 把每一種位元組放在次段開頭，逐一比對首代的名稱及數字規則。 */
static void check_token_byte_classes(void) {
    char input[2050];
    input[2049]=0;
    memset(input,'0',2048);
    for(int mode=10;mode<=11;mode++) {
        for(int c=0;c<=255;c++) {
            input[2048]=(char)c;
            int accepted=mode==10 ? word(input[2048]) : digit(input[2048]);
            assert(scan_source_span(input,mode==11)==input+2048+accepted);
            TokenSpan q={.next=input,.end=input+2049,.mode=mode};
            SeedMachine machine={.context=&q,.host=token_span_host};
            int64_t result=run_scan_unit(voiles_diagnostic_entry,machine,&q.budget,&q.next,SCAN_MORE,0);
            assert(result==(accepted ? 0 : mode==10 ? 1 : 2));
            assert(q.next==input+2048+accepted && q.budget==2047);
        }
    }
}
#endif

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

/* 同位、相鄰、間隙及倒退不得重跑二分搜尋。舊索引不能跨表誤命中。 */
static void check_token_hint(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    assert(!tokens && !token_count);
    SeedToken rows[]={{1,3,2},{4,6,2},{7,9,2},{9,9,9}};
    source=" ab cd ef";
    tokens=rows; token_count=4;
    const size_t offsets[]={0,1,3,4,7,6,4,1,9,7,0};
    const size_t expected[]={0,0,1,1,2,2,1,0,3,2,0};
#ifdef VOILES_DIAGNOSTIC
    token_hint=0;
#endif
    for(size_t i=0;i<sizeof offsets/sizeof *offsets;i++) {
        cursor=source+offsets[i];
#ifdef VOILES_DIAGNOSTIC
        TokenSearch q={.high=token_count,.offset=offsets[i],.mid=SIZE_MAX};
        SeedMachine machine={.context=&q,.host=token_search_host};
        size_t index=expected[i];
        int nearby=index<=token_hint+1 && token_hint<=index+1;
        assert(voiles_diagnostic_entry(&machine)==0 && q.low==index && q.high==index);
        assert((q.mid==SIZE_MAX)==nearby);
#endif
        assert(current_token()==&rows[expected[i]]);
    }
    cursor=source+9;
    assert(current_token()==&rows[3]);
    /* 表長相同、起點不同，隨後縮至只有 EOF。 */
    SeedToken moved[]={{0,1,2},{2,3,2},{4,5,2},{5,5,9}};
    tokens=moved; source="a b c"; cursor=source+3;
    assert(current_token()==&moved[2]);
    SeedToken empty[]={{0,0,9}};
    tokens=empty; token_count=1; source=cursor="";
    assert(current_token()==empty);
    tokens=NULL; token_count=0;
    source=saved_source; cursor=saved_cursor;
    puts("精簡記號相鄰查詢與換表通過");
}

/* 逐筆檢查傳回索引，時間僅作同機量測，不設定跨機器時間門檻。 */
static void benchmark_tokens(void) {
    const char *const labels[]={"repeat","forward","backward","jump"};
    enum { TRIALS=3, QUERIES=65536 };
#ifdef VOILES_DIAGNOSTIC
    const char *implementation="voil";
#else
    const char *implementation="c";
#endif
    char *input=malloc(4*LARGE+1);
    SeedToken *table=malloc((LARGE+1)*sizeof *table);
    assert(input && table);
    for(size_t i=0;i<LARGE;i++) {
        memcpy(input+4*i,"ab  ",4);
        table[i]=(SeedToken){4*i,4*i+2,2};
    }
    input[4*LARGE]=0;
    table[LARGE]=(SeedToken){4*LARGE,4*LARGE,9};
    source=input; tokens=table; token_count=LARGE+1;
    for(size_t kind=0;kind<4;kind++) {
        for(int trial=0;trial<TRIALS;trial++) {
            size_t sum=0;
            clock_t start=clock();
            for(size_t i=0;i<QUERIES;i++) {
                size_t index=kind==0 ? LARGE/2 : kind==1 ? i%token_count :
                             kind==2 ? LARGE-i%token_count : (i*7919)%token_count;
                cursor=input+4*index;
                const SeedToken *found=current_token();
                assert(found==&table[index]);
                sum+=(size_t)(found-table);
            }
            clock_t end=clock();
            printf("%s,%d,%zu\n",labels[kind],trial,sum);
            if(start!=(clock_t)-1 && end!=(clock_t)-1 && end>=start)
                fprintf(stderr,"token_lookup,%s,%s,%d,%d,%.3f\n",implementation,labels[kind],
                        trial,QUERIES,1000000.0*(double)(end-start)/(double)CLOCKS_PER_SEC);
        }
    }
    tokens=NULL; token_count=0; source=cursor="";
    free(table); free(input);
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

    /* EOF 也占一筆。讓 EOF 分別落在段末前、段末及次段第一筆。 */
    for(size_t count=2046;count<=2048;count++) {
        used=0;
        for(size_t i=0;i<count;i++) {
            input[i]='+';
            int length=snprintf(rows+used,64,"5 %zu %zu\n",i,i+1);
            assert(length>0 && length<64);
            used+=(size_t)length;
        }
        strcpy(input+count,"\r\n#x");
        int length=snprintf(rows+used,64,"9 %zu %zu\n",count+4,count+4);
        assert(length>0 && length<64);
        cursor=source=input;
        read_tokens(rows);
        assert(cursor==source && token_count==count+1 && tokens[count].kind==9);
        assert(tokens[count].start==count+4 && tokens[count].end==count+4);
        free(tokens); tokens=NULL; token_count=0;
    }

    memset(input,'a',LARGE); input[LARGE]=0;
    validate_span((SeedToken){0,LARGE,2});
    memset(input,'7',LARGE);
    validate_span((SeedToken){0,LARGE,3});
    input[0]='"'; input[LARGE]='7'; input[LARGE+1]='"'; input[LARGE+2]=0;
    input[2048]='\\'; input[2049]='"';
    input[8192]='\\'; input[8193]='\n';
    validate_span((SeedToken){0,LARGE+2,4});
    assert(cursor==source);
    source=cursor="fn id 42 \"\" -> + -";
    read_tokens("1 0 2\n2 3 5\n3 6 8\n4 9 11\n6 12 14\n5 15 16\n5 17 18\n9 18 18\n");
    assert(token_count==8 && cursor==source && tokens[6].kind==5);
    free(tokens); tokens=NULL; token_count=0;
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
    static const struct { const char *key,*text; size_t length; unsigned tag; } invalid[]={
        {"span-keyword","fn",2,2}, {"span-identifier","fnn",3,1},
        {"span-name-cut","abc",2,2}, {"span-int-cut","123",2,3},
        {"span-name-order","a!c",2,1}, {"span-int-order","1a2",2,2},
        {"span-short-quote","\"",1,4}, {"span-missing-quote","\"x",2,4},
        {"span-quote-kind","\"\"",2,5}, {"span-arrow-cut","->",1,5},
        {"span-arrow-kind","->",2,5}, {"span-symbol-wide","++",2,5},
        {"span-hash","#",1,5}, {"span-high-byte","\xc2\xa2",1,5},
        {"span-symbol-kind","+",1,6}
    };
    for(size_t i=0;i<sizeof invalid/sizeof invalid[0];i++) {
        if(!strcmp(kind,invalid[i].key)) {
            source=cursor=invalid[i].text;
            validate_span((SeedToken){0,invalid[i].length,invalid[i].tag});
            return 99;
        }
    }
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
    } else if(!strcmp(kind,"span-row-wide")) {
        source=cursor="ab"; read_tokens("4294967298 0 2\n9 2 2\n");
    } else if(!strcmp(kind,"span-row-wide-eof")) {
        source=cursor=""; read_tokens("4294967305 0 0\n");
    } else if(!strcmp(kind,"span-row-early")) {
        source=cursor="ab"; read_tokens("9 0 2\n");
    } else if(!strcmp(kind,"span-row-order")) {
        source=cursor="ab"; read_tokens("7 1 2\n");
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
    for(size_t span=2047;span<=2049;span++) {
        assert(scan_symbol_chain(table+2,2+span)==table+1+span);
        table[2+span].start++;
        assert(scan_symbol_chain(table+2,LARGE)==table+1+span);
        table[2+span].start--;
        table[2+span].kind=1;
        assert(scan_symbol_chain(table+2,LARGE)==table+1+span);
        assert(scan_symbol_chain(table+2+span,LARGE)==table+2+span);
        table[2+span].kind=5;
    }
    assert(scan_symbol_chain(table+LARGE,LARGE+1)==table+LARGE);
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

/* 末位恰為 5 時，跨段尾數中的最後一個非零位決定是否進位。 */
static void check_numeric_boundaries(void) {
    const char *saved_source=source,*saved_cursor=cursor,*saved_start=decimal_start;
    /* 固定 1 的編碼為 383 × 10^16 + 10^15，獨立於初代的捨入實作。 */
    const int64_t one=INT64_C(3831000000000000000);
    const char halfway[]="1.0000000000000005";
    char input[BOUNDARY+64];
    assert(!tokens);
    const size_t lengths[]={0,2047,2048,2049,4096,BOUNDARY};
    for(size_t i=0;i<sizeof lengths/sizeof *lengths;i++) {
        size_t count=lengths[i],start=sizeof halfway-1;
        memcpy(input,halfway,start);
        memset(input+start,'0',count);
        strcpy(input+start+count,";");
        source=cursor=input;
        assert(decimal_literal_value()==one && cursor==input+start+count);
        strcpy(input+start+count,"1;");
        cursor=input;
        assert(decimal_literal_value()==one+1 && cursor==input+start+count+1);
        strcpy(input,"-0x");
        memset(input+3,'0',count);
        strcpy(input+3+count,"8000000000000000;");
        cursor=input;
        assert(case_integer(0)==INT64_MIN && *cursor==';');
#ifdef VOILES_INTEGER_VALUES
        /* 公開常值可跨段消耗分隔符，不可吞掉尾端符號。 */
        memset(input,'_',count);
        strcpy(input+count,"9223372036854775807;");
        cursor=input;
        MagnitudeScan q={.limit=INT64_MAX,.base=10,.mode=1};
#ifdef VOILES_SEED_DIGITS
        q.advance=seed_digit_decimal;
#endif
        assert(scan_magnitude(&q)==0 && q.value==INT64_MAX && *cursor==';');
        cursor=input;
        input[count+18]='8';
        q.value=0; q.found=0;
        assert(scan_magnitude(&q)==-1 && cursor==input+count+18);
        cursor=input;
        input[count]=';';
        q.value=0; q.found=0;
        assert(scan_magnitude(&q)==-2 && cursor==input+count);
#endif
    }
    decimal_start=saved_start;
    source=saved_source; cursor=saved_cursor;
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
    for(size_t span=2047;span<=2050;span++) {
        memset(input,'0',span);
        input[span]=0;
        source=cursor=input;
        skip_precision_zeros();
        assert(cursor==input+span-1 && !strcmp(cursor,"0"));
    }
    source=cursor="";
    skip_precision_zeros();
    assert(cursor==source);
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
/* 以恰好跨段的符號排列區分區塊深度、最末 except 及預讀游標。 */
static void check_flow_scans(void) {
    const char *saved_source=source,*saved_cursor=cursor;
    DiagnosticSite saved=diagnostic;
    char input[9000];
    assert(!tokens && !rust);
    for(int count=2045;count<=2051;count++) {
        memset(input,'+',sizeof input);
        strcpy(input+count,"{{\"}\" # }\r\n} }tail");
        source=cursor=input;
        skip_block();
        assert(!strcmp(cursor,"tail"));
        const char *tails[]={"if(true){}","var x:bool","const x:Optional[int]","return 42}"};
        for(size_t i=0;i<sizeof tails/sizeof *tails;i++) {
            memset(input,'+',sizeof input);
            input[0]='{';
            snprintf(input+count,sizeof input-count,"if(true){} var x:bool} %s",tails[i]);
            cursor=input;
            diagnostic=(DiagnosticSite){0};
            inspect_flow_body();
            assert(cursor==input && diagnostic.control_flow==(i==0));
            assert(diagnostic.typed_local==(i==1 || i==2));
        }
        const char *heads[]={"if {","if {} else {","try {} except E {"};
        const char *ends[]={"}","return 42}","else {}}","except E {}}"};
        for(size_t i=0;i<3;i++) for(size_t j=0;j<4;j++) {
            size_t n=strlen(heads[i]);
            memcpy(input,heads[i],n);
            memset(input+n,'+',count);
            snprintf(input+n+count,sizeof input-n-count,"} %s",ends[j]);
            cursor=input;
            int expected=j==1 || (i==2 && j>=2);
            assert(at_native_statement()==expected && cursor==input);
        }
        /* 在 else 之前恰好換段時，不能再從一般語句分派開始。 */
        memcpy(input,"if {",4);
        memset(input+4,'+',count);
        strcpy(input+4+count,"} else {return 42}}");
        cursor=input;
        assert(!at_native_statement() && cursor==input);
    }
    source=saved_source; cursor=saved_cursor; diagnostic=saved;
}

int main(int argc,char **argv) {
    file="pending-boundary";
    source=cursor="";
    for(size_t i=0;i<LARGE;i++) {
        int length=snprintf(spelling[i],sizeof spelling[i],"pending_%zu",i);
        assert(length>0 && (size_t)length<sizeof spelling[i]);
        entries[i]=(Span){spelling[i],(size_t)length};
    }
    if(argc==2 && !strcmp(argv[1],"--benchmark-tokens")) {
        benchmark_tokens();
        return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--benchmark-membership")) {
        benchmark_membership();
        return 0;
    }
    if(argc==2 && !strncmp(argv[1],"mixed-",6)) return reject_mixed_header(argv[1]);
    if(argc==2 && !strncmp(argv[1],"header-",7)) return reject_header(argv[1]);
    if(argc==2 && !strncmp(argv[1],"arg-",4)) return reject_call_argument(argv[1]);
    if(argc==2 && !strncmp(argv[1],"owner-",6)) return reject_stale_owner(argv[1]);
    if(argc==2 && !strncmp(argv[1],"move-",5)) return move_rejection(argv[1]);
    if(argc==2 && !strncmp(argv[1],"type-",5)) return collection_rejection(argv[1]);
    if(argc==2 && !strncmp(argv[1],"site-",5)) return diagnostic_rejection(argv[1]);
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
#ifdef VOILES_LOCAL_RULES
    check_indexed_unit();
#endif
    check_name_search();
    check_visible_binding();
    check_move_search();
    check_exit_changes();
#ifdef VOILES_LOOPS
    check_loop_pass();
#endif
#ifdef VOILES_BRANCHES
    check_branch_pass(0);
    check_branch_pass(1);
#endif
    check_structured_names();
    check_fixed_names();
    check_collection_probes();
    check_signature_probes();
    check_module_ranges();
    check_header_passes();
    check_collection_shadow();
    check_optional_shadow();
    check_optional_masks();
    check_collection_moves();
    check_collection_sites();
    check_call_edges();
    check_alias_prefix();
    check_imported_owners();
    check_text_ownership();
    check_method_boundaries();
    check_flow_scans();
    check_graph_passes();
    check_indirect_reads();
    check_growing_queue(1024);
    check_growing_queue(1025);
    check_growing_queue(2049);
    check_signature_passes();
    check_signature_order();
    check_argument_labels();
    check_node_call_probe();
    check_standard_probe();
    check_argument_orders();
    check_argument_mapping();
    check_membership_and_partials();
    check_node_headers();
    check_argument_output();
    check_text_arguments(0);
    check_mixed_header(2049);
    check_mixed_header(2050);
    check_record_move_order();
    check_record_construction();
    check_record_layout();
    check_output_batches();
    check_global_slots();
    check_shared_slots();
    check_delimiter_boundaries();
    check_quote_fraction();
    check_site_paths();
    check_source_policy();
    check_position_policy();
    check_token_prefix();
    check_message_selection();
    check_read_diagnostics();
    check_source_spans();
    check_trivia_boundaries();
#ifdef VOILES_DIAGNOSTIC
    check_token_byte_classes();
#endif
    check_token_lookup();
    check_token_hint();
    check_token_load();
    check_source_boundaries();
    check_numeric_boundaries();
    check_final_source_scans();
    check_scope();
    check_join();
    puts("初始化分段邊界通過");
    return 0;
}
