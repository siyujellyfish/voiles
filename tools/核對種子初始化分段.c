/* 直接驗證真實宿主與重建 voil 單元，不讓來源語句解析預算遮蔽集合邊界。 */
#include <assert.h>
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
    free(signatures);
    free(records);
    signatures=NULL;
    records=NULL;
    signature_count=record_count=0;
    assert(!signature_of(entries[0]) && !record_type(entries[0]));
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

int main(void) {
    file="pending-boundary";
    source=cursor="";
    for(size_t i=0;i<LARGE;i++) {
        int length=snprintf(spelling[i],sizeof spelling[i],"pending_%zu",i);
        assert(length>0 && (size_t)length<sizeof spelling[i]);
        entries[i]=(Span){spelling[i],(size_t)length};
    }
    const size_t sizes[]={0,1,BOUNDARY-1,BOUNDARY,BOUNDARY+1,LARGE};
    for(size_t i=0;i<sizeof sizes/sizeof *sizes;i++) check_copy(sizes[i]);
    check_commit(BOUNDARY-1);
    check_commit(BOUNDARY);
    check_commit(BOUNDARY+1);
    check_field_commit();
    check_name_search();
    check_structured_names();
    check_scope();
    check_join();
    puts("初始化分段邊界通過");
    return 0;
}
