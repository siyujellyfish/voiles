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

// 欄位採數字識別碼；同一組具名純量欄位使用同一個 C 值佈局。
fn field_id(name: &str) -> String {
    let mut id = String::from("m");
    for byte in name.bytes() {
        write!(id, "{byte:02x}").unwrap();
    }
    id
}

fn shape<'a>(
    fields: impl Iterator<Item = &'a str>,
    shapes: &mut BTreeMap<Vec<String>, usize>,
) -> usize {
    let mut keys: Vec<_> = fields.map(field_id).collect();
    keys.sort();
    let next = shapes.len();
    *shapes.entry(keys).or_insert(next)
}

struct Function<'a> {
    uses_text: &'a std::cell::Cell<bool>,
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
            LocalText::Literal(s) => format!("text({},{},site)", c_literal(s), s.len()),
            LocalText::Grapheme(n, i) => format!(
                "grapheme(v{},{},site)",
                self.locals.get(n)?,
                self.offset(i)?
            ),
            LocalText::Move(n) => format!("take(&v{})", self.locals.get(n)?),
            LocalText::Standard(call) => self.standard(call)?,
            LocalText::Call(call) => self.invocation(call)?,
            LocalText::Formatted(parts) => {
                let mut expr = String::from("({ Builder b={0}; ");
                for part in parts {
                    match part {
                        FormatPart::Literal(s) => writeln!(expr,"append(&b,{},{},site);",c_literal(s),s.len()),
                        FormatPart::Boolean(n) => writeln!(expr,"{{ int yes=({})!=0; append(&b,yes?\"true\":\"false\",yes?4:5,site); }}",self.number(n)?),
                        FormatPart::Decimal(n) | FormatPart::Hex(n) => writeln!(expr,"format_int(&b,{}, {},site);",self.number(n)?,usize::from(matches!(part,FormatPart::Hex(_)))),
                        FormatPart::Text(n) => { let id=self.locals.get(n)?; writeln!(expr,"append(&b,v{id}->data,v{id}->size,site);") }
                        FormatPart::Float(..) => return None,
                    }.ok()?;
                }
                expr.push_str("finish(&b,site); })");
                expr
            }
            _ => return None,
        })
    }

    fn invocation(&self, call: &TextInvocation) -> Option<String> {
        let mut code = String::from("({ ");
        for (_, slot, arg) in &call.arguments {
            match arg {
                Argument::Integer(n) => writeln!(code, "int64_t arg{slot}={};", self.number(n)?),
                Argument::Text(t) => writeln!(code, "AUTO_TEXT arg{slot}={};", self.text(t)?),
                Argument::SharedText(n) => {
                    writeln!(code, "Text *arg{slot}=v{};", self.locals.get(n)?)
                }
            }
            .ok()?;
        }
        write!(code, "f{}(depth+1,site", self.functions.get(&call.target)?).ok()?;
        for slot in 0..call.arguments.len() {
            write!(code, ",arg{slot}").ok()?;
        }
        code.push_str("); })");
        Some(code)
    }

    fn standard(&self, call: &StandardCall) -> Option<String> {
        self.uses_text.set(true);
        Some(match (call.name.as_str(), call.args.as_slice()) {
            ("argc", []) => "((int64_t)arg_count)".into(),
            ("arg", [StandardArg::Int(n)]) => format!("argument({},site)", self.number(n)?),
            (name @ ("read_utf8" | "stdout" | "stderr"), [arg]) => {
                let source = match arg {
                    StandardArg::Read(n) => format!("retain(v{})", self.locals.get(n)?),
                    StandardArg::Text(t) => self.text(t)?,
                    _ => return None,
                };
                let op = if name == "read_utf8" {
                    "read_text(tmp,site)".into()
                } else {
                    format!("print_text({name},tmp,site)")
                };
                format!("({{ AUTO_TEXT tmp={source}; {op}; }})")
            }
            _ => return None,
        })
    }

    fn number(&self, n: &Number) -> Option<String> {
        Some(match n {
            Number::Member {
                owner,
                field,
                receiver: None,
            }
            | Number::BoolMember(owner, field) => format!(
                "read_field(v{}.{},site)",
                self.locals.get(owner)?,
                field_id(field)
            ),
            Number::Consume { target, from, .. } => format!(
                "f{}(depth+1,site,v{})",
                self.functions.get(target)?,
                self.locals.get(from)?
            ),
            Number::TextLength(n) => format!("length(v{},site)", self.locals.get(n)?),
            Number::LocalByte(n, i, j) => format!(
                "byte_at(v{},{},{},site)",
                self.locals.get(n)?,
                self.offset(i)?,
                self.offset(j)?
            ),
            Number::Standard(call) => self.standard(call)?,
            Number::TextCall(call) => self.invocation(call)?,
            Number::Constant(n) => format!("((int64_t)UINT64_C({}))", *n as u64),
            Number::Local(name) => format!("v{}", self.locals.get(name)?),
            Number::Binary(a, op, b) if matches!(op, '+' | '-' | '*' | '/') => {
                let (a, b) = (self.number(a)?, self.number(b)?);
                format!("({{ int64_t left={a}; int64_t right={b}; arithmetic(left,'{op}',right,site); }})")
            }
            Number::Logic(op, a, b) => {
                let (a, b) = (self.number(a)?, self.number(b)?);
                let op = match *op {
                    "and" => return Some(format!("(({a}) && ({b}))")),
                    "or" => return Some(format!("(({a}) || ({b}))")),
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
            Number::Call(name, false) => format!("f{}(depth+1,site)", self.functions.get(name)?),
            Number::ScalarCall {
                target,
                awaited: false,
                arguments,
            } => {
                let mut expr = String::from("({ ");
                for (_, slot, value) in arguments {
                    writeln!(expr, "int64_t arg{slot}={};", self.number(value)?).ok()?;
                }
                write!(expr, "f{}(depth+1,site", self.functions.get(target)?).ok()?;
                for slot in 0..arguments.len() {
                    write!(expr, ",arg{slot}").ok()?;
                }
                expr.push_str("); })");
                expr
            }
            _ => return None,
        })
    }
}

impl LinkedProgram {
    pub(crate) fn native_c_source(&self) -> Result<Option<String>, ModuleError> {
        Ok(self.emit_c(self.checked_plan()?))
    }

    fn emit_c(&self, plan: &Program) -> Option<String> {
        if !plan.globals.is_empty() {
            return None;
        }
        let functions = plan
            .bodies
            .keys()
            .enumerate()
            .map(|(i, n)| (n.clone(), i))
            .collect();
        let budget = crate::execution::ExecutionBudget::default();
        let mut header = String::from(include_str!("native_scalar.c"));
        let mut shapes = BTreeMap::new();
        let uses_text = std::cell::Cell::new(false);
        let mut prototypes = String::new();
        let mut bodies = String::new();
        for (name, body) in &plan.bodies {
            let mut f = Function {
                uses_text: &uses_text,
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
                "int" | "bool" => "int64_t",
                "str" => {
                    uses_text.set(true);
                    "Text *"
                }
                _ => return None,
            };
            let mut decl = format!(
                "static {ret} f{}(unsigned depth,const char *site",
                functions.get(name)?
            );
            let mut records = BTreeMap::new();
            let mut text_slots = BTreeSet::new();
            for p in &signature.params {
                let id = f.local(&p.name);
                match p.ty.as_str() {
                    "int" | "bool" => write!(decl, ",int64_t v{id}").ok()?,
                    "str" => {
                        uses_text.set(true);
                        text_slots.insert(id);
                        write!(decl, ",Text *p{id}").ok()?;
                    }
                    name => {
                        let (_, definition) = self.graph.resolve_struct(first.module, name)?;
                        if !definition
                            .fields
                            .iter()
                            .all(|p| matches!(p.ty.as_str(), "int" | "bool"))
                        {
                            return None;
                        }
                        let record = shape(
                            definition.fields.iter().map(|p| p.name.as_str()),
                            &mut shapes,
                        );
                        records.insert(id, record);
                        write!(decl, ",Record{record} v{id}").ok()?;
                    }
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
                    Action::Construct(name, fields, _) => {
                        if fields
                            .iter()
                            .any(|field| field.kind == crate::mixed_struct_runtime::ScalarKind::Str)
                        {
                            return None;
                        }
                        let record = shape(fields.iter().map(|p| p.name.as_str()), &mut shapes);
                        records.insert(f.local(name), record);
                    }
                    Action::StoreText { target, .. } => {
                        uses_text.set(true);
                        text_slots.insert(f.local(target));
                    }
                    _ => {}
                }
            }
            for id in 0..f.locals.len() {
                if text_slots.contains(&id) {
                    let init = if id < parameters {
                        format!("retain(p{id})")
                    } else {
                        "NULL".into()
                    };
                    writeln!(bodies, "AUTO_TEXT v{id}={init};").ok()?;
                } else if let Some(record) = records.get(&id) {
                    if id >= parameters {
                        writeln!(bodies, "Record{record} v{id}={{0}};").ok()?;
                    }
                } else if id >= parameters {
                    writeln!(bodies, "int64_t v{id}=0;").ok()?;
                }
            }
            for (index, step) in body.iter().enumerate() {
                if !step.handlers.is_empty() || step.active_view || !step.expire.is_empty() {
                    return None;
                }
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
                    "L{index}: site={site}; if(++steps > {}) fail(site,\"執行步數已耗盡\");",
                    budget.max_steps
                )
                .ok()?;
                match &step.action {
                    Action::Construct(name, fields, supplied) => {
                        let id = f.locals.get(name)?;
                        writeln!(bodies, "v{id}=(Record{}){{0}};", records.get(id)?).ok()?;
                        for (field, value) in supplied {
                            let value = match value {
                                MemberValue::Integer(n) | MemberValue::Boolean(n) => f.number(n)?,
                                _ => return None,
                            };
                            writeln!(bodies, "v{id}.{}=(Field){{{value},1}};", field_id(field))
                                .ok()?;
                        }
                        for field in fields
                            .iter()
                            .filter(|p| !supplied.iter().any(|(n, _)| n == &p.name))
                        {
                            let value = match &field.default {
                                Some(ApprovedSeed::Int(n)) => *n,
                                Some(ApprovedSeed::Bool(b)) => i64::from(*b),
                                None => continue,
                                _ => return None,
                            };
                            writeln!(
                                bodies,
                                "v{id}.{}=(Field){{(int64_t)UINT64_C({}),1}};",
                                field_id(&field.name),
                                value as u64
                            )
                            .ok()?;
                        }
                        continue;
                    }
                    Action::WriteMember {
                        owner,
                        field,
                        value,
                        ..
                    } => {
                        let value = match value {
                            MemberValue::Integer(n) | MemberValue::Boolean(n) => f.number(n)?,
                            _ => return None,
                        };
                        writeln!(
                            bodies,
                            "v{}.{}=(Field){{{value},1}};",
                            f.locals.get(owner)?,
                            field_id(field)
                        )
                    }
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
                            let Storage::Text(n) = slot else {
                                return None;
                            };
                            writeln!(bodies, "release(&v{});", f.locals.get(n)?).ok()?;
                        }
                        continue;
                    }
                    _ => return None,
                }
                .ok()?;
            }
            writeln!(bodies, "L{}: abort();\n}}", body.len()).ok()?;
        }
        if uses_text.get() {
            header.push_str(&unicode::runtime());
        }
        for (fields, id) in shapes {
            header.push_str("typedef struct { ");
            for field in fields {
                write!(header, "Field {field}; ").ok()?;
            }
            writeln!(header, "}} Record{id};").ok()?;
        }
        header.push_str(&prototypes);
        header.push_str(&bodies);
        let args = if uses_text.get() {
            "arg_count=argc-1; arg_values=argv+1;"
        } else {
            ""
        };
        writeln!(
            header,
            "int main(int argc,char **argv) {{ {args} return (uint8_t)f{}(0,\"\"); }}",
            functions.get("main")?
        )
        .ok()?;
        Some(header)
    }
}
