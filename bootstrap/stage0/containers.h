/* Integer collections use the same owned nodes as the public C backend. */
static Names integer_lists, text_dicts, nested_lists, nested_dicts, borrowed_nodes, moved_nodes, selections;
static int uses_nodes;

static int collection_kind(Span n) {
    if(!contains(&locals,n)) return 0;
    Span d=locals.items[local_index(n)];
    if(declaration_in(&integer_lists,d)) return 1;
    if(declaration_in(&text_dicts,d)) return 2;
    if(declaration_in(&nested_lists,d)) return 3;
    if(declaration_in(&nested_dicts,d)) return 4;
    return 0;
}

static size_t collection_slot(Span n,int write) {
    size_t id=local_index(n);
    Span d=locals.items[id];
    if(!collection_kind(n) || declaration_in(&moved_nodes,d)) error("容器不存在或已移交");
    if(write && (declaration_in(&selections,d) || declaration_in(&borrowed_nodes,d))) error("容器仍有元素借用");
    if(write==1 && !writable_slot(id)) error("容器不可變");
    return id;
}

static void node_move(Span n,int kind) {
    size_t id=collection_slot(n,2);
    if(collection_kind(n)!=kind) error("容器元素型別不符");
    expect("."); expect("move"); expect("("); expect(")");
    append(&moved_nodes,locals.items[id]);
    fprintf(out,"move_node(&local_%zu)",id);
}

/* 巢狀容器只接受已核准的兩層 int 清單；內層元素由外層持有。 */
static void nested_insert(size_t id,int dict) {
    fputs("{\n",out);
    if(dict) {
        fputs("AUTO_TEXT key=",out);
        if(at("\"")) text_literal(0);
        else fprintf(out,"retain(local_%zu)",text_id(name()));
        expect(":"); fputs(";\n",out);
    }
    expect("[");
    fputs("AUTO_NODE child=node(LIST,0,SEED_SITE);\n",out);
    if(!take("]")) {
        do {
            fputs("{\n",out);
            native_sum(0);
            fputs("add_item(child,NULL,node(INTEGER,operand_0,SEED_SITE),SEED_SITE); }\n",out);
        } while(take(","));
        expect("]");
    }
    if(dict) fprintf(out,"set_key(local_%zu,0,take(&key),move_node(&child),SEED_SITE); }\n",id);
    else fprintf(out,"add_item(local_%zu,NULL,move_node(&child),SEED_SITE); }\n",id);
}

static void collection_insert(size_t id,int dict,int literal) {
    fputs("{\n",out);
    if(dict) {
        fputs("AUTO_TEXT key=",out);
        if(at("\"")) text_literal(0);
        else fprintf(out,"retain(local_%zu)",text_id(name()));
        expect(literal?":":",");
        fputs(";\n",out);
    }
    native_sum(0);
    if(dict) fprintf(out,"set_key(local_%zu,0,take(&key),node(INTEGER,operand_0,SEED_SITE),SEED_SITE); }\n",id);
    else fprintf(out,"add_item(local_%zu,NULL,node(INTEGER,operand_0,SEED_SITE),SEED_SITE); }\n",id);
}

static int at_collection_binding(void) {
    const char *saved=cursor;
    int found=0;
    if(take("var") || take("const")) {
        (void)name();
        found=take(":") && (at("list") || at("dict"));
    }
    cursor=saved;
    return found;
}

static void collection_binding(void) {
    int mutable=take("var");
    if(!mutable) expect("const");
    Span n=name();
    if(contains(&locals,n) || bool_name(n)) error("重複容器名稱");
    expect(":");
    int dict=take("dict");
    if(dict) { expect("{"); expect("str"); expect(","); }
    else { expect("list"); expect("["); }
    int nested=take("list");
    if(nested) expect("[");
    expect("int");
    if(nested) expect("]");
    expect(dict?"}":"]");
    int kind=nested?(dict?4:3):(dict?2:1);
    expect("=");
    uses_nodes=uses_text=1;
    size_t id=locals.count;
    fprintf(out,"AUTO_NODE local_%zu=",id);
    if(take(dict?"{":"[")) {
        fprintf(out,"node(%s,0,SEED_SITE);\n",dict?"DICT":"LIST");
        if(!take(dict?"}":"]")) {
            do {
                if(nested) nested_insert(id,dict);
                else collection_insert(id,dict,1);
            } while(take(","));
            expect(dict?"}":"]");
        }
    } else {
        node_move(name(),kind);
        fputs(";\n",out);
    }
    append(&locals,n);
    append(nested?(dict?&nested_dicts:&nested_lists):(dict?&text_dicts:&integer_lists),n);
    if(mutable) append(&mutable_slots,n);
}

static void collection_method(void) {
    Span n=name();
    size_t id=collection_slot(n,1);
    int kind=collection_kind(n);
    if(kind>2) error("巢狀容器只支援唯讀選取");
    int dict=kind==2;
    expect("."); expect(dict?"set":"append"); expect("(");
    collection_insert(id,dict,0);
    expect(")");
}

static int flow_block(void);
static int native_with(void) {
    expect("with");
    Span n=name();
    size_t id=collection_slot(n,0), base=locals.count;
    expect("[");
    fputs("{\n",out);
    int kind=collection_kind(n);
    if(kind==2 || kind==4) {
        fputs("AUTO_TEXT key=",out);
        if(at("\"")) text_literal(0);
        else fprintf(out,"retain(local_%zu)",text_id(name()));
        fprintf(out,"; AUTO_NODE selected=SEED_CHECK(select_key(local_%zu,0,key,SEED_SITE));\n",id);
    } else {
        native_sum(0);
        fprintf(out,"AUTO_NODE selected=SEED_CHECK(select_index(local_%zu,operand_0,SEED_SITE));\n",id);
    }
    expect("]"); expect("as");
    Span alias=name();
    if(contains(&locals,alias) || bool_name(alias)) error("重複元素名稱");
    append(&selections,locals.items[id]); append(&locals,alias);
    if(kind>2) {
        append(&integer_lists,alias);
        append(&borrowed_nodes,alias);
        fprintf(out,"Node *local_%zu=selected;\n",base);
    } else fprintf(out,"int64_t local_%zu=scalar(selected,SEED_SITE);\n",base);
    int terminal=flow_block();
    locals.count=base;
    --selections.count;
    fputs("}\n",out);
    return terminal;
}
