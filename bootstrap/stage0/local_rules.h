/* 只在初始化分析時查詢宣告身分。布林名稱獨立儲存，沒有 locals 槽位。 */
#ifdef VOILES_LOCAL_RULES
static int64_t local_fact(void *context,const char *op,const char *key) {
    LocalQuery *q=context;
    Span n=q->name;
    if(!strcmp(op,"next_pending")) {
        if(q->index>=q->input->count || q->index==q->limit) return 0;
        q->name=q->input->items[q->index++];
        return 1;
    }
    if(!strcmp(op,"keep_pending")) { append(q->output,n); return 0; }
    if(!strcmp(op,"clear_pending")) { q->output->count=0; return 0; }
    if(strcmp(op,"local_fact")) abort();
    if(!strcmp(key,"lookup")) {
        if(q->kind==LOOKUP_BOOL) return 8;
        if(q->kind==LOCAL_MEMBER) return 9;
        return 0;
    }
    if(!strcmp(key,"complete")) return q->kind==COMPLETE_INIT;
    if(!strcmp(key,"copy")) return q->kind==COPY_PENDING;
    if(!strcmp(key,"matches_pending")) return same(n,q->target);
    if(!strcmp(key,"remove_pending")) {
        q->output->items[q->index-1]=q->output->items[--q->output->count];
        return 0;
    }
    if(!strcmp(key,"classify")) return q->kind==TYPE_OF_SLOT;
    if(!strcmp(key,"set")) return q->kind==JOIN_PATHS || q->kind==LEAVE_SCOPE;
    if(!strcmp(key,"scope")) return q->kind==LEAVE_SCOPE;
    if(!strcmp(key,"member")) return declaration_in(q->lookup,n);
    if(!strcmp(key,"other_exits")) return q->other_exits;
    if(!strcmp(key,"current_exits")) return q->current_exits && !q->index;
    if(!strcmp(key,"pending")) return q->kind==PENDING_READ;
    if(!strcmp(key,"write_bool")) return q->kind==WRITE_BOOL;
    if(!strcmp(key,"mutable_bool")) return contains(&bool_vars,n);
    if(!strcmp(key,"constant_bool")) return contains(&bool_consts,n);
    if(!strcmp(key,"container_binding")) return q->kind==DECLARE_COLLECTION;
    if(!strcmp(key,"integer")) return q->kind==DECLARE_INT;
    if(!strcmp(key,"bool_name")) return bool_name(n);
    if(!strcmp(key,"rust")) return rust;
    if(!strcmp(key,"visible")) return q->index!=SIZE_MAX;
    if(!strcmp(key,"pending_name")) return contains(&uninitialized,n);
    if(q->index==SIZE_MAX) abort();
    Span slot=locals.items[q->index];
    if(!strcmp(key,"local_member")) return declaration_in(q->lookup,slot);
    if(!strcmp(key,"pending_slot")) return declaration_in(&uninitialized,slot);
    if(!strcmp(key,"outer")) return nesting && q->index<scope_base[nesting-1].ints;
    if(!strcmp(key,"parameter_scope")) return nesting==1 && !single_source_io && !host_imported;
    if(!strcmp(key,"text")) return declaration_in(&text_locals,slot);
    if(!strcmp(key,"decimal")) return declaration_in(&decimal_locals,slot);
    if(!strcmp(key,"optional")) return declaration_in(&optional_ints,slot);
    if(!strcmp(key,"collection")) return declared_collection(slot);
    if(!strcmp(key,"record")) return local_record_type(slot).n!=0;
    if(!strcmp(key,"borrowed")) return declaration_in(&borrowed_nodes,slot);
    abort();
}
static int local_rule(LocalQuery q) {
    SeedMachine machine={.host=local_fact,.context=&q};
    if(q.kind==COMPLETE_INIT || q.kind==COPY_PENDING || q.kind==JOIN_PATHS || q.kind==LEAVE_SCOPE) {
        /* 空表和已退出的另一臂仍執行一次，讓 voil 清除目前路徑的義務。 */
        int64_t result=(!q.input->count || q.other_exits)
            ? voiles_local_rules_entry(&machine)
            : run_indexed_unit(voiles_local_rules_entry,machine,&q.index,&q.limit,q.input->count,8192);
        if(result && !(q.kind==COMPLETE_INIT && result==1)) abort();
        return 0;
    }
    return (int)voiles_local_rules_entry(&machine);
}
#else
static int local_rule(LocalQuery q) {
    if(q.kind==COPY_PENDING) {
        for(size_t i=0;i<q.input->count;i++) append(q.output,q.input->items[i]);
        return 0;
    }
    if(q.kind==COMPLETE_INIT) {
        for(size_t i=0;i<q.input->count;i++) if(same(q.input->items[i],q.target)) {
            q.output->items[i]=q.output->items[--q.output->count];
            break;
        }
        return 0;
    }
    if(q.kind==TYPE_OF_SLOT) {
        Span d=locals.items[q.index];
        if(declaration_in(&optional_ints,d)) return SLOT_OPTIONAL;
        int kind=declared_collection(d);
        if(kind) return kind;
        if(declaration_in(&text_locals,d)) return SLOT_TEXT;
        if(declaration_in(&decimal_locals,d)) return SLOT_DECIMAL;
        if(local_record_type(d).n) return SLOT_RECORD;
        return SLOT_INT;
    }
    if(q.kind==JOIN_PATHS || q.kind==LEAVE_SCOPE) {
        if(q.current_exits) q.output->count=0;
        if(!q.other_exits) for(size_t i=0;i<q.input->count;i++) {
            Span n=q.input->items[i];
            if(declaration_in(q.lookup,n)==(q.kind==LEAVE_SCOPE)) append(q.output,n);
        }
        return 0;
    }
    if(q.kind==PENDING_READ) return q.index==SIZE_MAX ? contains(&uninitialized,q.name)
        : declaration_in(&uninitialized,locals.items[q.index]);
    if(q.kind==WRITE_BOOL) return contains(&bool_vars,q.name);
    if(bool_name(q.name)) return 0;
    if(q.index==SIZE_MAX) return 1;
    if(!nesting || q.index>=scope_base[nesting-1].ints) return 0;
    if(nesting==1 && !single_source_io && !host_imported) return 0;
    if(q.kind==DECLARE_COLLECTION) return slot_type(q.index)>0;
    return q.kind==DECLARE_INT && !rust && slot_type(q.index)==SLOT_INT &&
           !declaration_in(&borrowed_nodes,locals.items[q.index]);
}
#endif

/* 保留快照的原始順序；快照與目前狀態使用各自的儲存空間。 */
static Names copy_pending(void) {
    Names copy={0};
    if(local_rule((LocalQuery){.kind=COPY_PENDING,.input=&uninitialized,.output=&copy})) abort();
    return copy;
}

/* 分支合併取聯集，離開作用域時只保留入口即存在且仍未初始化的宣告。 */
static void join_pending(Names *output,const Names *other,int other_exits,int current_exits) {
    LocalQuery q={.kind=JOIN_PATHS,.input=other,.lookup=output,.output=output,
                  .other_exits=other_exits,.current_exits=current_exits};
    if(local_rule(q)) abort();
}
static Names pending_after_scope(const Names *entry) {
    Names remaining={0};
    LocalQuery q={.kind=LEAVE_SCOPE,.input=entry,.lookup=&uninitialized,.output=&remaining};
    if(local_rule(q)) abort();
    return remaining;
}
