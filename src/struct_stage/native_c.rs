//! 從已通過檢查的控制流程計畫產生 Linux x86-64 GNU 原生程式。
use super::*;
use std::fmt::Write;

fn c_literal(text: &str) -> String {
    let mut result = String::from("\"");
    for byte in text.bytes() {
        write!(result, "\\{byte:03o}").unwrap();
    }
    result.push('"');
    result
}

mod unicode {
    include!("../grapheme_data.rs");
    use std::fmt::Write;

    pub(super) fn runtime() -> String {
        let mut out = String::from("enum {Other,Start,LV,LVT,CR,LF,Control,L,V,T,Extend,ZWJ,SpacingMark,Prepend,Consonant,Linker,Extended_Pictographic,Regional_Indicator};\ntypedef struct {uint32_t first,last; unsigned prop;} Range;\n");
        for (name, rows) in [("GCB", GCB), ("EP", EP), ("INCB", INCB)] {
            writeln!(out, "static const Range {name}[] = {{").unwrap();
            for (lo, hi, property) in rows {
                writeln!(out, "{{{lo},{hi},{property}}},").unwrap();
            }
            out.push_str("};\n");
        }
        out.push_str(include_str!("native_text.c"));
        out
    }
}

#[derive(Clone)]
struct Function<'a> {
    uses_text: &'a std::cell::Cell<bool>,
    guarded: bool,
    max_steps: usize,
    functions: &'a BTreeMap<String, usize>,
    locals: BTreeMap<String, usize>,
}

impl Function<'_> {
    fn local(&mut self, name: &str) -> usize {
        let next = self.locals.len();
        *self.locals.entry(name.to_owned()).or_insert(next)
    }

    fn offset(&self, value: &StringOffset) -> Option<String> {
        match value {
            StringOffset::Constant(i) => Some(format!("((int64_t)UINT64_C({}))", *i as u64)),
            StringOffset::Named(n) => Some(format!("v{}", self.locals.get(n)?)),
        }
    }

    fn text(&self, value: &LocalText) -> Option<String> {
        self.uses_text.set(true);
        Some(match value {
            LocalText::CaughtMessage => "text(caught,strlen(caught),site)".into(),
            LocalText::Literal(s) => format!("text({},{},site)", c_literal(s), s.len()),
            LocalText::Grapheme(n, i) => format!(
                "CHECK_VALUE(grapheme(v{},{},site))",
                self.locals.get(n)?,
                self.offset(i)?
            ),
            LocalText::Move(n) => format!("take(&v{})", self.locals.get(n)?),
            LocalText::Standard(call) => self.standard(call)?,
            LocalText::Call(call) => self.invocation(call)?,
            LocalText::Formatted(parts) => {
                let mut expr = String::from("({ __attribute__((cleanup(drop_builder))) Builder b={0}; ");
                for part in parts {
                    match part {
                        FormatPart::Literal(s) => writeln!(expr,"append(&b,{},{},site);",c_literal(s),s.len()),
                        FormatPart::Boolean(n) => writeln!(expr,"{{ int yes=({})!=0; append(&b,yes?\"true\":\"false\",yes?4:5,site); }}",self.number(n)?),
                        FormatPart::Decimal(n) | FormatPart::Hex(n) => writeln!(expr,"format_int(&b,{}, {},site);",self.number(n)?,usize::from(matches!(part,FormatPart::Hex(_)))),
                        FormatPart::Text(n) => { let id=self.locals.get(n)?; writeln!(expr,"append(&b,v{id}->data,v{id}->size,site);") }
                        FormatPart::Float(n,p) => writeln!(expr,"format_decimal(&b,{},{},site);", self.number(n)?, p.map_or(-1, |n| n as i32)),
                    }.ok()?;
                }
                expr.push_str("finish(&b,site); })");
                expr
            }
            LocalText::Replace(change) => self.local_replace(change)?,
        })
    }

    fn local_replace(&self, change: &LocalReplacement) -> Option<String> {
        let rhs = match &change.rhs {
            GraphemeReplacement::Literal(s) => format!("text({},{},site)",c_literal(s),s.len()),
            GraphemeReplacement::Named(n) => format!("retain(v{})",self.locals.get(n)?),
        };
        Some(format!("({{ AUTO_TEXT rhs={rhs}; CHECK_VALUE(replace_text(&v{},{},rhs,site)); }})",
                     self.locals.get(&change.owner)?,self.offset(&change.index)?))
    }

    fn invocation(&self, call: &TextInvocation) -> Option<String> {
        let mut code = String::from("({ ");
        for (_, slot, arg) in &call.arguments {
            match arg {
                Argument::Integer(n) => writeln!(code, "int64_t arg{slot}={};", self.number(n)?),
                Argument::Text(t) => writeln!(code, "AUTO_TEXT arg{slot}=NULL; arg{slot}={};", self.text(t)?),
                Argument::SharedText(n) => {
                    writeln!(code, "Text *arg{slot}=v{};", self.locals.get(n)?)
                }
            }
            .ok()?;
        }
        write!(code, "CHECK_VALUE(f{}(depth+1,site", self.functions.get(&call.target)?).ok()?;
        for slot in 0..call.arguments.len() {
            write!(code, ",arg{slot}").ok()?;
        }
        code.push_str(")); })");
        Some(code)
    }

    fn standard(&self, call: &StandardCall) -> Option<String> {
        self.uses_text.set(true);
        if self.guarded { return None; }
        Some(match (call.name.as_str(), call.args.as_slice()) {
            ("argc", []) => "((int64_t)arg_count)".into(),
            ("arg", [StandardArg::Int(n)]) => format!("argument({},site)", self.number(n)?),
            (name @ ("read_utf8" | "read_bytes" | "stdout" | "stderr"), [arg]) => {
                let source = match arg {
                    StandardArg::Read(n) => format!("retain(v{})", self.locals.get(n)?),
                    StandardArg::Text(t) => self.text(t)?,
                    _ => return None,
                };
                let op = if name == "read_utf8" {
                    "read_text(tmp,site)".into()
                } else if name == "read_bytes" {
                    "read_byte_list(tmp,site)".into()
                } else {
                    format!("print_text({name},tmp,site)")
                };
                format!("({{ AUTO_TEXT tmp=NULL; tmp={source}; {op}; }})")
            }
            (name @ ("path_join" | "write_utf8" | "file_len" | "file_byte" | "process_run" | "write_bytes"),args) => {
                let mut code=String::from("({ ");
                for (i,arg) in args.iter().enumerate() {
                    match arg {
                        StandardArg::Int(n)=>write!(code,"int64_t a{i}={}; ",self.number(n)?),
                        StandardArg::Read(n)=>write!(code,"AUTO_TEXT a{i}=retain(v{}); ",self.locals.get(n)?),
                        StandardArg::Text(t)=>write!(code,"AUTO_TEXT a{i}=NULL; a{i}={}; ",self.text(t)?),
                    }.ok()?;
                }
                let call=match name {
                    "path_join"=>"join_text_path(a0,a1,site)".into(),
                    "write_utf8"=>"write_data(a0,a1->data,a1->size,site)".into(),
                    "file_len"=>"file_size(a0,site)".into(),
                    "file_byte"=>"file_byte(a0,a1,site)".into(),
                    "process_run"=>{
                        let list=(0..args.len()).map(|i|format!("a{i}")).collect::<Vec<_>>().join(",");
                        format!("run_process((Text*[]){{{list}}},{},site)",args.len())
                    }
                    _=>{
                        let list=(1..args.len()).map(|i|format!("a{i}")).collect::<Vec<_>>().join(",");
                        let values=if list.is_empty() {"NULL".into()} else {format!("(int64_t[]){{{list}}}")};
                        format!("write_list(a0,{values},{},site)",args.len()-1)
                    }
                };
                write!(code,"{call}; }})").ok()?;
                code
            }
            _ => return None,
        })
    }

    fn node_literal(&self, value: &containers::Value) -> Option<String> {
        use containers::Value;
        match value {
            Value::Integer(n) => Some(format!(
                "node(INTEGER,(int64_t)UINT64_C({}),site)",
                *n as u64
            )),
            Value::Boolean(b) => Some(format!("node(BOOLEAN,{},site)", u8::from(*b))),
            Value::Decimal(n) => Some(format!("node(DECIMAL,(int64_t)UINT64_C({}),site)", *n as u64)),
            Value::Text(t) => Some(format!("text_node(text({},{},site),site)", c_literal(t), t.len())),
            Value::CopyFrom(n) => Some(format!("keep(v{})", self.locals.get(n)?)),
            Value::Missing => Some("node(MISSING,0,site)".into()),
            Value::Dict(items) => {
                let mut code = String::from("({ Node *dict=node(DICT,0,site); ");
                for (key, value) in items {
                    let args = match key {
                        containers::Key::Text(t) => {
                            format!("0,text({},{},site)", c_literal(t), t.len())
                        }
                        containers::Key::Index(n) => {
                            format!("(int64_t)UINT64_C({}),NULL", *n as u64)
                        }
                    };
                    writeln!(
                        code,
                        "set_key(dict,{args},{},site);",
                        self.node_literal(value)?
                    )
                    .ok()?;
                }
                code.push_str("dict; })");
                Some(code)
            }
            Value::List(items) => {
                let mut code = String::from("({ Node *list=node(LIST,0,site); ");
                for item in items {
                    writeln!(
                        code,
                        "add_item(list,NULL,{},site);",
                        self.node_literal(item)?
                    )
                    .ok()?;
                }
                code.push_str("list; })");
                Some(code)
            }
        }
    }

    fn item(&self, value: &ContainerItem) -> Option<String> {
        match value {
            ContainerItem::Decimal(n) => Some(format!("node(DECIMAL,{},site)", self.number(n)?)),
            ContainerItem::Literal(v) => self.node_literal(v),
            ContainerItem::Scalar(n, b) => Some(format!(
                "node({},{},site)",
                if *b { "BOOLEAN" } else { "INTEGER" },
                self.number(n)?
            )),
            ContainerItem::Record(fields) => {
                let mut code = String::from("({ AUTO_NODE record=node(RECORD,0,site); ");
                for (field, value) in fields {
                    writeln!(
                        code,
                        "add_item(record,{},{},site);",
                        c_literal(field),
                        self.item(value)?
                    )
                    .ok()?;
                }
                code.push_str("move_node(&record); })");
                Some(code)
            }
        }
    }

    fn collection_call(&self, call: &CollectionCall) -> Option<String> {
        let mut code = String::from("({ ");
        for (_, slot, arg) in &call.arguments {
            match arg {
                CollectionArgument::Scalar(n) => {
                    writeln!(code, "int64_t arg{slot}={};", self.number(n)?).ok()?
                }
                CollectionArgument::Optional(item) => {
                    writeln!(code, "AUTO_NODE arg{slot}=NULL; arg{slot}={};", self.item(item)?).ok()?
                }
                CollectionArgument::Move(_) => {}
            }
        }
        for (_, slot, arg) in &call.arguments {
            if let CollectionArgument::Move(n) = arg {
                writeln!(
                    code,
                    "AUTO_NODE arg{slot}=move_node(&v{});",
                    self.locals.get(n)?
                )
                .ok()?;
            }
        }
        write!(code, "CHECK_VALUE(f{}(depth+1,site", self.functions.get(&call.target)?).ok()?;
        for slot in 0..call.arguments.len() {
            write!(code, ",arg{slot}").ok()?;
        }
        code.push_str(")); })");
        Some(code)
    }

    fn collection(&self, init: &ContainerInit) -> Option<String> {
        match init {
            ContainerInit::Literal(v) => self.node_literal(&v.runtime()?),
            ContainerInit::Optional(v) => self.item(v),
            ContainerInit::Move(n) => Some(format!("move_node(&v{})", self.locals.get(n)?)),
            ContainerInit::Call(c) => self.collection_call(c),
            ContainerInit::ReadBytes(call) => self.standard(call),
        }
    }

    fn member(&self, value: &MemberValue) -> Option<String> {
        Some(match value {
            MemberValue::Text(s) => format!("text_node(text({},{},site),site)",c_literal(s),s.len()),
            MemberValue::Integer(n) => format!("node(INTEGER,{},site)", self.number(n)?),
            MemberValue::Boolean(n) => format!("node(BOOLEAN,{},site)", self.number(n)?),
        })
    }

    fn method(&self, call: &MethodCall) -> Option<String> {
        let mut inner=self.clone();
        let owner=self.locals.get(&call.owner)?;
        let mut code=String::from("({ ");
        for (i, (_,n)) in call.arguments.iter().enumerate() {
            writeln!(code,"int64_t actual{i}={};",self.number(n)?).ok()?;
        }
        for (i,(name,_)) in call.arguments.iter().enumerate() {
            writeln!(code,"int64_t v{}=actual{i};",inner.local(name)).ok()?;
        }
        let depth_limit=crate::execution::ExecutionBudget::default().max_call_frames;
        writeln!(code,"if(depth+1>={depth_limit}) fail(site,\"執行步數已耗盡\"); int64_t result=0;").ok()?;
        for step in &call.steps {
            writeln!(code,"{{ const char *site={}; if(++steps>{}) fail(site,\"執行步數已耗盡\"); result={};",
                     c_literal(&step.site),self.max_steps,inner.number(&step.value)?).ok()?;
            if let Some(field)=&step.write {
                let tag=if step.boolean {"BOOLEAN"} else {"INTEGER"};
                writeln!(code,"write_field(v{owner},{},node({tag},result,site),site);",c_literal(field)).ok()?;
            }
            code.push('}');
        }
        code.push_str("result; })");
        Some(code)
    }

    fn number(&self, n: &Number) -> Option<String> {
        Some(match n {
            Number::FromCollection(c) => self.collection_call(c)?,
            Number::Container(name, read) => {
                let id = self.locals.get(name)?;
                match read {
                    ContainerRead::Scalar => format!("CHECK_VALUE(scalar(v{id},site))"),
                    ContainerRead::Tag => format!("((int64_t)v{id}->tag)"),
                    ContainerRead::Length => format!("((int64_t)v{id}->size)"),
                    ContainerRead::Field(f) => format!("CHECK_VALUE(field_number(v{id},{},site))", c_literal(f)),
                }
            }
            Number::ViewByte(n,i,j) => format!("CHECK_VALUE(byte_at(v{}->text,{},{},site))",
                self.locals.get(n)?, self.offset(i)?, self.offset(j)?),
            Number::Edit(name, edit) => {
                let id = self.locals.get(name)?;
                match edit.as_ref() {
                    Edit::Append(item) => format!("add_item(v{id},NULL,{},site)", self.item(item)?),
                    Edit::Pop => format!("CHECK_VALUE(pop_number(v{id},site))"),
                    Edit::ReplaceOptional(item) => format!("({{ put_node(&v{id},{}); (int64_t)0; }})", self.item(item)?),
                    Edit::Set(key, item) => {
                        let (index, text) = match key {
                            ContainerKey::Index(n) => (self.number(n)?, "NULL".into()),
                            ContainerKey::Text(t) => ("0".into(), format!("text({},{},site)",c_literal(t),t.len())),
                            ContainerKey::NamedText(n) => ("0".into(), format!("retain(v{})",self.locals.get(n)?)),
                        };
                        format!("({{ int64_t index={index}; AUTO_TEXT key={text}; Node *item={}; set_key(v{id},index,take(&key),item,site); }})",self.item(item)?)
                    }
                }
            }
            Number::GlobalInt(slot) => format!("g{slot}"),
            Number::Byte(place, i, j) => format!(
                "CHECK_VALUE(byte_at(g{},{},{},site))",
                place.slot,
                self.offset(i)?,
                self.offset(j)?
            ),
            Number::Method(call) => self.method(call)?,
            Number::MemberByte(n,field,i,j) => format!("CHECK_VALUE(field_byte(v{},{},{},{},site))",self.locals.get(n)?,c_literal(field),self.offset(i)?,self.offset(j)?),
            Number::Member {
                owner,
                field,
                receiver: _,
            }
            | Number::BoolMember(owner, field) => format!(
                "CHECK_VALUE(field_number(v{},{},site))",
                self.locals.get(owner)?,
                c_literal(field)
            ),
            Number::Consume { target, from, .. } => format!(
                "({{ AUTO_NODE transferred=move_node(&v{}); CHECK_VALUE(f{}(depth+1,site,transferred)); }})",
                self.locals.get(from)?,
                self.functions.get(target)?
            ),
            Number::ParseInt(n) => format!("CHECK_VALUE(parse_int(v{},site))", self.locals.get(n)?),
            Number::TextLength(n) => format!("length(v{},site)", self.locals.get(n)?),
            Number::LocalByte(n, i, j) => format!(
                "CHECK_VALUE(byte_at(v{},{},{},site))",
                self.locals.get(n)?,
                self.offset(i)?,
                self.offset(j)?
            ),
            Number::Standard(call) => self.standard(call)?,
            Number::TextCall(call) => self.invocation(call)?,
            Number::Constant(n) => format!("((int64_t)UINT64_C({}))", *n as u64),
            Number::Local(name) => format!("v{}", self.locals.get(name)?),
            Number::Binary(a, op, b) if matches!(op, '+' | '-' | '*' | '/' | '÷' | '%' | '^') => {
                let (a, b) = (self.number(a)?, self.number(b)?);
                let op = if *op == '÷' { 'F' } else { *op };
                format!("({{ int64_t left={a}; int64_t right={b}; CHECK_VALUE(arithmetic(left,'{op}',right,site)); }})")
            }
            Number::Decimal(a,op,b) => format!("({{ int64_t left={}; int64_t right={}; CHECK_VALUE(decimal_math(left,'{op}',right,site)); }})",self.number(a)?,self.number(b)?),
            Number::Logic(op, a, b) => {
                let (a, b) = (self.number(a)?, self.number(b)?);
                let op = match *op {
                    "and" => return Some(format!("(({a}) && ({b}))")),
                    "or" => return Some(format!("(({a}) || ({b}))")),
                    "decimal!=" => return Some(format!("({{ int64_t left={a}; int64_t right={b}; decimal_unequal(left,right); }})")),
                    "lt" => "<",
                    value @ ("==" | "!=" | "<" | "<=" | ">" | ">=") => value,
                    _ => return None,
                };
                format!("({{ int64_t left={a}; int64_t right={b}; left {op} right; }})")
            }
            Number::Choice(test, yes, no) => format!(
                "(({}) ? ({}) : ({}))",
                self.number(test)?,
                self.number(yes)?,
                self.number(no)?
            ),
            Number::Call(name, _) => {
                format!("CHECK_VALUE(f{}(depth+1,site))", self.functions.get(name)?)
            }
            Number::ScalarCall {
                target,
                awaited: _,
                arguments,
            } => {
                let mut expr = String::from("({ ");
                for (_, slot, value) in arguments {
                    writeln!(expr, "int64_t arg{slot}={};", self.number(value)?).ok()?;
                }
                write!(expr, "CHECK_VALUE(f{}(depth+1,site", self.functions.get(target)?).ok()?;
                for slot in 0..arguments.len() {
                    write!(expr, ",arg{slot}").ok()?;
                }
                expr.push_str(")); })");
                expr
            }
            _ => return None,
        })
    }
}

impl LinkedProgram {
    pub(crate) fn native_c_source(&self, max_steps: usize) -> Result<Option<String>, ModuleError> {
        Ok(self.emit_c(self.checked_plan()?, max_steps))
    }

    fn emit_c(&self, plan: &Program, max_steps: usize) -> Option<String> {
        let guarded = plan.bodies.values().flatten().any(|step| !step.handlers.is_empty());
        let functions = plan
            .bodies
            .keys()
            .enumerate()
            .map(|(i, n)| (n.clone(), i))
            .collect();
        let budget = crate::execution::ExecutionBudget::default();
        let mut header = String::from(include_str!("native_scalar.c"));
        header.push_str(include_str!("native_decimal.c"));
        let uses_text = std::cell::Cell::new(false);
        let mut uses_collections = false;
        let mut prototypes = String::new();
        let mut bodies = String::new();
        for (name, body) in &plan.bodies {
            let mut f = Function {
                uses_text: &uses_text,
                guarded,
                max_steps,
                functions: &functions,
                locals: BTreeMap::new(),
            };
            let first = body.first()?;
            let local_name = name.split_once(':').map_or(name.as_str(), |(_, n)| n);
            let signature = self.graph.units[first.module]
                .functions
                .iter()
                .find(|p| p.name == local_name)?;
            let ret = match signature.result_ty.as_str() {
                "int" | "bool" | "float" | "none" => "int64_t",
                "str" => {
                    uses_text.set(true);
                    "Text *"
                }
                ty if stored_type(ty) || self.graph.resolve_struct(first.module,ty).is_some() => {
                    uses_collections = true;
                    "Node *"
                }
                _ => return None,
            };
            let mut decl = format!(
                "static {ret} f{}(unsigned depth,const char *site",
                functions.get(name)?
            );
            let mut nodes = BTreeSet::new();
            let mut text_slots = BTreeSet::new();
            for p in &signature.params {
                let id = f.local(&p.name);
                match p.ty.as_str() {
                    "int" | "bool" | "float" => write!(decl, ",int64_t v{id}").ok()?,
                    "str" => {
                        uses_text.set(true);
                        text_slots.insert(id);
                        write!(decl, ",Text *p{id}").ok()?;
                    }
                    ty if stored_type(ty) || self.graph.resolve_struct(first.module,ty).is_some() => {
                        uses_collections = true;
                        nodes.insert(id);
                        write!(decl, ",Node *p{id}").ok()?;
                    }
                    _ => return None,
                }
            }
            let parameters = f.locals.len();
            decl.push(')');
            writeln!(prototypes, "{decl};").ok()?;
            writeln!(
                bodies,
                "{decl} {{\nif(depth >= {}) fail(site,\"執行步數已耗盡\");",
                budget.max_call_frames
            )
            .ok()?;
            for step in body {
                match &step.action {
                    Action::Bind(n, _) => {
                        f.local(n);
                    }
                    Action::Select { alias: name, .. } | Action::Container(name, _) => {
                        uses_collections = true;
                        nodes.insert(f.local(name));
                    }
                    Action::Construct(name,..) | Action::ReceiveObject {owner:name,..}
                    | Action::RelocateObject {target:name,..} => {
                        uses_collections = true;
                        nodes.insert(f.local(name));
                    }
                    Action::StoreText { target, .. } => {
                        uses_text.set(true);
                        text_slots.insert(f.local(target));
                    }
                    _ => {}
                }
            }
            for id in 0..f.locals.len() {
                if nodes.contains(&id) {
                    let init = if id < parameters {
                        format!("keep(p{id})")
                    } else {
                        "NULL".into()
                    };
                    writeln!(bodies, "AUTO_NODE v{id}={init};").ok()?;
                } else if text_slots.contains(&id) {
                    let init = if id < parameters {
                        format!("retain(p{id})")
                    } else {
                        "NULL".into()
                    };
                    writeln!(bodies, "AUTO_TEXT v{id}={init};").ok()?;
                } else if id >= parameters {
                    writeln!(bodies, "int64_t v{id}=0;").ok()?;
                }
            }
            let mut targets = BTreeSet::new();
            bodies.push_str("int handler = -1; const char *caught=NULL;\n");
            for (index, step) in body.iter().enumerate() {
                let target = if step.handlers.is_empty() { -1 } else { targets.insert(index); index as isize };
                let unit = &self.graph.units[step.module];
                let pos = unit.source.span(step.span.0, step.span.1).start;
                let site = c_literal(&format!(
                    "{}:{}:{}",
                    unit.path.display(),
                    pos.line,
                    pos.column
                ));
                writeln!(
                    bodies,
                    "L{index}: handler={target}; site={site}; if(++steps > {}) fail(site,\"執行步數已耗盡\");",
                    max_steps
                )
                .ok()?;
                match &step.action {
                    Action::Construct(name, fields, supplied) => {
                        let id = f.locals.get(name)?;
                        writeln!(bodies,"put_node(&v{id},node(RECORD,0,site));").ok()?;
                        for (field,value) in supplied {
                            writeln!(bodies,"write_field(v{id},{},{},site);",c_literal(field),f.member(value)?).ok()?;
                        }
                        for field in fields.iter().filter(|p| !supplied.iter().any(|(n,_)| n==&p.name)) {
                            let value=match &field.default {
                                Some(ApprovedSeed::Int(n))=>format!("node(INTEGER,(int64_t)UINT64_C({}),site)",*n as u64),
                                Some(ApprovedSeed::Bool(b))=>format!("node(BOOLEAN,{},site)",u8::from(*b)),
                                Some(ApprovedSeed::Str(t))=>format!("text_node(text({},{},site),site)",c_literal(t),t.len()),
                                None=>continue,
                                _=>return None,
                            };
                            writeln!(bodies,"write_field(v{id},{},{value},site);",c_literal(&field.name)).ok()?;
                        }
                        continue;
                    }
                    Action::WriteMember {owner,field,value,..} =>
                        writeln!(bodies,"write_field(v{},{},{},site);",f.locals.get(owner)?,c_literal(field),f.member(value)?),
                    Action::ReturnObject(n)=>writeln!(bodies,"return move_node(&v{});",f.locals.get(n)?),
                    Action::ReceiveObject{target,owner}=>writeln!(bodies,"put_node(&v{},CHECK_VALUE(f{}(depth+1,site)));",f.locals.get(owner)?,functions.get(target)?),
                    Action::RelocateObject{source,target,moving}=>{
                        let id=f.locals.get(source)?;
                        let value=if *moving {format!("move_node(&v{id})")} else {format!("copy_record(v{id},site)")};
                        writeln!(bodies,"put_node(&v{},{value});",f.locals.get(target)?)
                    }
                    Action::Select {
                        alias,
                        owner,
                        key: ContainerKey::Index(index),
                    } => writeln!(
                        bodies,
                        "put_node(&v{},CHECK_VALUE(select_index(v{},{},site)));",
                        f.locals.get(alias)?,
                        f.locals.get(owner)?,
                        f.number(index)?
                    ),
                    Action::Container(n, init) => writeln!(
                        bodies,
                        "put_node(&v{},{});",
                        f.locals.get(n)?,
                        f.collection(init)?
                    ),
                    Action::ReturnCollection(n) => {
                        writeln!(bodies, "return move_node(&v{});", f.locals.get(n)?)
                    }
                    Action::ReturnOptional(item) => writeln!(bodies, "return {};", f.item(item)?),
                    Action::StoreInt(slot,n)=>writeln!(bodies,"g{slot}={};",f.number(n)?),
                    // checked_plan resolves aliases to their owner and checks live loans at each call.
                    Action::BorrowLocal{..} | Action::Loan(..) => continue,
                    Action::Write(place, value) => {
                        let rhs = match value {
                            Text::Literal(t) => format!("text({},{},site)",c_literal(t),t.len()),
                            Text::Grapheme(p,i) => format!("CHECK_VALUE(grapheme(g{},{},site))",p.slot,f.offset(i)?),
                        };
                        writeln!(bodies,"store(&g{},{rhs});",place.slot)
                    }
                    Action::Replace(place,i,value) => {
                        let rhs = match value {
                            Replacement::Literal(t) => format!("text({},{},site)",c_literal(t),t.len()),
                            Replacement::Named(p) => format!("retain(g{})",p.slot),
                        };
                        writeln!(bodies,"{{ AUTO_TEXT rhs={rhs}; AUTO_TEXT result=NULL; result=CHECK_VALUE(replace_text(&g{},{},rhs,site)); }}",place.slot,f.offset(i)?)
                    }
                    Action::ReplaceLocal(change) => writeln!(bodies,"{{ AUTO_TEXT result=NULL; result={}; }}",f.local_replace(change)?),
                    Action::Select {alias,owner,key:ContainerKey::Text(t)}=>writeln!(bodies,"{{AUTO_TEXT key=text({},{},site); put_node(&v{},CHECK_VALUE(select_key(v{},0,key,site)));}}",c_literal(t),t.len(),f.locals.get(alias)?,f.locals.get(owner)?),
                    Action::Select {alias,owner,key:ContainerKey::NamedText(n)}=>writeln!(bodies,"put_node(&v{},CHECK_VALUE(select_key(v{},0,v{},site)));",f.locals.get(alias)?,f.locals.get(owner)?,f.locals.get(n)?),
                    Action::Jump(target) => writeln!(bodies, "goto L{target};"),
                    Action::Unless(test, target) => {
                        writeln!(bodies, "if(!({})) goto L{target};", f.number(test)?)
                    }
                    Action::Bind(n, value) => {
                        writeln!(bodies, "v{}={};", f.locals.get(n)?, f.number(value)?)
                    }
                    Action::Return(value) => writeln!(bodies, "return {};", f.number(value)?),
                    Action::Evaluate(value) => writeln!(bodies, "(void)({});", f.number(value)?),
                    Action::ReturnText(t) => writeln!(bodies, "return {};", f.text(t)?),
                    Action::StoreText { target, value, .. } => writeln!(
                        bodies,
                        "store(&v{},{});",
                        f.locals.get(target)?,
                        f.text(value)?
                    ),
                    Action::DropStorage(slots) => {
                        for slot in slots.iter().rev() {
                            match slot {
                                Storage::Text(n) => {
                                    writeln!(bodies, "release(&v{});", f.locals.get(n)?)
                                }
                                Storage::Container(n) => {
                                    writeln!(bodies, "drop_node(&v{});", f.locals.get(n)?)
                                }
                            }
                            .ok()?;
                        }
                        continue;
                    }
                    _ => return None,
                }
                .ok()?;
            }
            writeln!(bodies, "L{}: abort();\non_error: switch(handler) {{", body.len()).ok()?;
            for index in targets {
                writeln!(bodies, "case {index}:").ok()?;
                for handler in &body[index].handlers {
                    let kind = match handler.category.as_str() {
                        "EvaluationError" => "EVALUATION",
                        "TypeConversationError" => "CONVERSION",
                        _ => return None,
                    };
                    writeln!(bodies, "if(fault_kind=={kind}) {{").ok()?;
                    for slot in &handler.cleanup {
                        match slot {
                            Storage::Text(n) => writeln!(bodies, "release(&v{});", f.locals.get(n)?),
                            Storage::Container(n) => writeln!(bodies, "drop_node(&v{});", f.locals.get(n)?),
                        }.ok()?;
                    }
                    writeln!(bodies, "caught=fault_message(); fault_site=NULL; goto L{}; }}", handler.target).ok()?;
                }
                bodies.push_str("break;\n");
            }
            bodies.push_str("} return 0;\n}\n");
        }
        let mut globals = String::new();
        let mut initial = String::new();
        let mut cleanup = String::new();
        for (slot, declaration) in plan.globals.iter().enumerate() {
            match &declaration.initial {
                Initial::Integer(n) => writeln!(
                    globals,
                    "static int64_t g{slot}=(int64_t)UINT64_C({});",
                    *n as u64
                )
                .ok()?,
                Initial::Text(t) => {
                    uses_text.set(true);
                    writeln!(globals, "static Text *g{slot};").ok()?;
                    writeln!(initial, "g{slot}=text({},{},\"\");", c_literal(t), t.len()).ok()?;
                    writeln!(cleanup, "release(&g{slot});").ok()?;
                }
            }
        }
        if uses_collections {
            uses_text.set(true);
        }
        if uses_text.get() {
            header.push_str(&unicode::runtime());
            header.push_str(include_str!("native_os.c"));
        }
        if uses_collections {
            header.push_str(include_str!("native_collection.c"));
        }
        header.push_str(&globals);
        header.push_str(&prototypes);
        header.push_str(&bodies);
        let args = if uses_text.get() {
            "signal(SIGPIPE,SIG_IGN); arg_count=argc-1; arg_values=argv+1;"
        } else {
            ""
        };
        writeln!(
            header,
            "int main(int argc,char **argv) {{ {args} {initial} int result=(uint8_t)f{}(0,\"\"); {cleanup} if(fault_site) fail(fault_site,fault_message()); return result; }}",
            functions.get("main")?
        )
        .ok()?;
        Some(header)
    }
}
