//! 私有自舉編譯器的宿主 ABI。沿用正式 lexer，宿主提供有界的記號與輸出緩衝區。
use crate::lexer::{self, Token, TokenKind};
use crate::source::Source;
use std::collections::{BTreeMap, BTreeSet};
use std::path::{Path, PathBuf};

#[derive(Debug)]
enum Fault { Syntax(String), Overflow, Conversion, Limit }
type R = Result<i64, Fault>;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
enum MatchKind { Integer, Boolean }

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
enum ExceptionKind { Evaluation, Conversion }

// A nested call's result kind is determined by the declared signature, not
// by its position in the source. Literal and moved arguments are already known.
#[derive(Debug)]
enum FactoryArgumentKind { Int, Str, StrBorrow, Call(String) }
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
enum CallArgumentUse {
    Int,
    StrLiteral { start: usize, end: usize },
    StrMove { start: usize, end: usize },
    StrBorrow { start: usize, end: usize },
}
struct FactoryCall {
    name: String,
    kinds: Vec<FactoryArgumentKind>,
    labels: Vec<Option<String>>,
    return_kind: Option<String>,
    // Byte offset of the argument list in the generated Rust, after evaluation.
    named_insert: Option<(usize, usize)>,
}

// Exported module signatures carry the same int/str contract as local calls.
// Parameter names are not types; keeping only arity can silently miscompile.
#[derive(Clone, Debug)]
struct FunctionSignature {
    param_names: Vec<String>,
    param_kinds: Vec<String>,
    param_modes: Vec<String>,
    return_kind: String,
}

struct IfScope {
    outer: BTreeMap<String, String>,
    then_exit: Option<(BTreeMap<String, String>, bool)>,
    continuing: bool,
    returned: bool,
}

struct LoopScope {
    outer: BTreeMap<String, String>,
    back_edge: Option<usize>,
}

struct TryFlow {
    id: usize,
    uninitialized: Vec<String>,
    normal_initialized: Vec<String>,
}

struct PendingTry {
    handler: bool,
    category: Option<ExceptionKind>,
    binding: Option<(String, Option<String>)>,
    outer_locals: BTreeMap<String, String>,
    normal_locals: Option<BTreeMap<String, String>>,
    flow: Option<TryFlow>,
}

struct Machine {
    tokens: Vec<Token>,
    cursor: usize,
    output: String,
    steps: usize,
    parser_depth: usize,
    sequence: Option<&'static str>,
    pending_negations: Vec<usize>,
    functions: BTreeMap<String, Vec<String>>,
    function_param_kinds: BTreeMap<String, Vec<String>>,
    function_param_modes: BTreeMap<String, Vec<String>>,
    function_return_kinds: BTreeMap<String, String>,
    str_factory_calls: Vec<FactoryCall>,
    str_factory_depth: usize,
    current_function: Option<String>,
    calls: Vec<(Option<String>, String, usize, Vec<String>)>,
    call_stack: Vec<usize>,
    argument_loans: Vec<BTreeSet<String>>,
    call_argument_uses: BTreeMap<(usize, usize), CallArgumentUse>,
    pending_parameter: Option<String>,
    module: Option<String>,
    uses_text_indices: bool,
    imports: BTreeSet<String>,
    import_headers: BTreeMap<usize, crate::struct_stage::modules::Import>,
    imported_functions: BTreeMap<String, (String, String)>,
    external_functions: BTreeMap<(String, String), FunctionSignature>,
    structures: BTreeMap<String, Vec<(String, i64)>>,
    current_structure: Option<String>,
    pending_field: Option<String>,
    locals: BTreeMap<String, String>,
    alias_last_use: BTreeMap<String, usize>,
    pending_local: Option<(String, String)>,
    pending_int_local: Option<(String, bool)>,
    pending_int_assignment: Option<(String, bool)>,
    pending_constructor: Option<String>,
    constructor_fields: BTreeSet<String>,
    list_items: usize,
    nested_rows: usize,
    nested_items: usize,
    dict_items: usize,
    dict_keys: BTreeSet<String>,
    pending_list_borrows: Vec<(String, Option<String>, BTreeMap<String, String>)>,
    pending_dict_borrow: Option<(String, Option<String>, BTreeMap<String, String>)>,
    pending_list_append: Option<String>,
    pending_dict_set: Option<(String, Option<String>)>,
    pending_matches: Vec<(Option<MatchKind>, BTreeSet<i64>, bool, usize,
        BTreeMap<String, String>, Vec<BTreeMap<String, String>>)>,
    while_scopes: Vec<LoopScope>,
    pending_if_scopes: Vec<IfScope>,
    pending_tries: Vec<PendingTry>,
    try_flow_sequence: usize,
}

impl Machine {
    fn enter(&mut self, depth: usize) -> Result<(), Fault> {
        self.parser_depth = depth;
        self.steps += 1;
        if depth >= 192 || self.steps > 650_000 {
            return Err(Fault::Limit);
        }
        Ok(())
    }
    fn token(&self) -> &TokenKind { &self.tokens[self.cursor].kind }
    fn matched_width(&self, text: &str) -> usize {
        if matches!(text, "!=" | "==" | "<=" | ">=") {
            let first = &self.tokens[self.cursor];
            let Some(second) = self.tokens.get(self.cursor + 1) else {return 0};
            return if first.end == second.start
                && first.kind == TokenKind::Symbol(char::from(text.as_bytes()[0]))
                && second.kind == TokenKind::Symbol('=') {2} else {0};
        }
        usize::from(match self.token() {
            TokenKind::Keyword(n) | TokenKind::Name(n) => n == text,
            TokenKind::Symbol(c) => text.len() == c.len_utf8() && text.starts_with(*c),
            TokenKind::Arrow => text == "->",
            _ => false,
        })
    }
    fn at(&self, text: &str) -> R { Ok(i64::from(self.matched_width(text) != 0)) }
    fn native_target(&self) -> R { Ok(0) }
    fn parser_phase(&self) -> R {
        Ok(match self.sequence {
            None => i64::from(self.cursor != 0),
            Some("local") => 2,
            Some(_) => 3,
        })
    }
    fn local_run(&mut self) -> R { self.sequence("local") }
    fn sequence_is(&self, kind: &str) -> R { Ok(i64::from(self.sequence == Some(kind))) }
    fn sequence(&mut self, kind: &'static str) -> R {
        let depth = self.parser_depth;
        let outer = self.sequence.replace(kind);
        // 巢狀序列共用本宣告的計步，結束或失敗時都還原外層。
        let result = loop {
            let start = self.cursor;
            match v_main(self, depth + 1) {
                Ok(0) => break Ok(0),
                Ok(1) if self.cursor > start => (),
                Err(error) => break Err(error),
                _ => break Err(Fault::Syntax("自舉序列無效或未前進".into())),
            }
        };
        self.sequence = outer;
        self.parser_depth = depth;
        result
    }
    fn native_action(&self, _: &str) -> R {
        Err(Fault::Syntax("原生發射動作需要 C 宿主".into()))
    }
    fn native_term(&self, slot: &str) -> R { self.native_action(slot) }
    fn native_add(&self, slot: &str) -> R { self.native_action(slot) }
    fn at_end(&self) -> R { Ok(i64::from(matches!(self.token(), TokenKind::End))) }
    fn at_integer(&self) -> R { Ok(i64::from(matches!(self.token(), TokenKind::Integer(_)))) }
    fn at_bool_binding(&self) -> R {
        let declaration = (self.matched_width("var") != 0 || self.matched_width("const") != 0)
            && self.tokens.get(self.cursor + 3).is_some_and(|t|
                matches!(&t.kind, TokenKind::Name(n) | TokenKind::Keyword(n) if n == "bool"));
        let assignment = self.at_bool_value()? != 0 && self.tokens.get(self.cursor + 1)
            .is_some_and(|t| t.kind == TokenKind::Symbol('='));
        Ok(i64::from(declaration || assignment))
    }
    fn at_bool_value(&self) -> R {
        Ok(i64::from(self.matched_width("true") != 0 || self.matched_width("false") != 0 ||
            matches!(self.token(), TokenKind::Name(name) if matches!(
                self.locals.get(name).map(String::as_str), Some("const:bool" | "var:bool")))))
    }
    fn bool_value(&mut self) -> R {
        if self.at_bool_value()? == 0 { return Err(Fault::Syntax("需要已初始化的 bool 值".into())); }
        for word in ["true", "false"] {
            if self.matched_width(word) != 0 { self.expect(word)?; return self.emit(word); }
        }
        let name = self.take_name()?;
        self.emit(&format!("v_{name}"))
    }
    fn bool_binding(&mut self) -> R {
        let mutable = self.matched_width("var") != 0;
        let declaration = mutable || self.matched_width("const") != 0;
        if declaration { self.expect(if mutable { "var" } else { "const" })?; }
        let name = self.take_name()?;
        if declaration {
            let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
                .is_some_and(|params| params.contains(&name));
            if parameter || self.locals.contains_key(&name) {
                return Err(Fault::Syntax(format!("重複區域名稱 {name}")));
            }
            self.expect(":")?;
            self.expect("bool")?;
            self.emit(if mutable { "let mut " } else { "let " })?;
        } else if self.locals.get(&name).map(String::as_str) != Some("var:bool") {
            return Err(Fault::Syntax(format!("{name} 不是可變 bool")));
        }
        self.expect("=")?;
        self.emit(&format!("v_{name} = "))?;
        v_condition_value(self, self.parser_depth + 1)?;
        if declaration {
            self.locals.insert(name, if mutable { "var:bool".into() } else { "const:bool".into() });
        }
        self.emit(";\n")
    }
    fn at_simple_local(&self) -> R {
        Ok(i64::from(self.at_bool_binding()? != 0 || self.at_empty_int_local()? != 0))
    }
    fn simple_local(&mut self) -> R {
        if self.at_bool_binding()? != 0 { self.bool_binding() } else { self.empty_int_local() }
    }
    fn at_int_local(&self) -> R {
        Ok(i64::from((self.matched_width("var") != 0 || self.matched_width("const") != 0)
            && self.tokens.get(self.cursor + 1).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| t.kind == TokenKind::Symbol(':'))
            && self.tokens.get(self.cursor + 3).is_some_and(|t|
                matches!(&t.kind, TokenKind::Name(n) | TokenKind::Keyword(n) if n == "int"))
            && self.tokens.get(self.cursor + 4).is_some_and(|t| t.kind == TokenKind::Symbol('='))))
    }
    fn at_empty_int_local(&self) -> R {
        Ok(i64::from(self.matched_width("var") != 0
            && self.tokens.get(self.cursor + 1).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| t.kind == TokenKind::Symbol(':'))
            && self.tokens.get(self.cursor + 3).is_some_and(|t|
                matches!(&t.kind, TokenKind::Name(n) | TokenKind::Keyword(n) if n == "int"))
            && !self.tokens.get(self.cursor + 4).is_some_and(|t| t.kind == TokenKind::Symbol('='))))
    }
    fn empty_int_local(&mut self) -> R {
        self.expect("var")?;
        let name = self.take_name()?;
        let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
            .is_some_and(|parameters| parameters.contains(&name));
        if parameter || self.locals.contains_key(&name) {
            return Err(Fault::Syntax(format!("重複區域名稱 {name}")));
        }
        self.expect(":")?;
        self.expect("int")?;
        self.locals.insert(name.clone(), "var:uninit:int".into());
        self.emit(&format!("let mut v_{name}: i64;\n"))
    }
    fn int_local_start(&mut self) -> R {
        if self.pending_int_local.is_some() {
            return Err(Fault::Syntax("int 區域宣告邊界無效".into()));
        }
        let mutable = self.matched_width("var") != 0;
        self.expect(if mutable { "var" } else { "const" })?;
        let name = self.take_name()?;
        let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
            .is_some_and(|parameters| parameters.contains(&name));
        if parameter || self.locals.contains_key(&name) {
            return Err(Fault::Syntax(format!("重複區域名稱 {name}")));
        }
        self.expect(":")?;
        self.expect("int")?;
        self.expect("=")?;
        self.emit(&format!("let {}v_{name}: i64 = ", if mutable { "mut " } else { "" }))?;
        // Publish only after the initializer is completely parsed and emitted.
        self.pending_int_local = Some((name, mutable));
        Ok(0)
    }
    fn int_local_finish(&mut self) -> R {
        let (name, mutable) = self.pending_int_local.take()
            .ok_or_else(|| Fault::Syntax("int 區域宣告邊界無效".into()))?;
        self.locals.insert(name, if mutable { "var:int" } else { "const:int" }.into());
        self.emit(";\n")
    }
    fn at_int_assignment(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Name(n)
            if matches!(self.locals.get(n).map(String::as_str), Some("var:int" | "const:int")))
            && self.tokens.get(self.cursor + 1).is_some_and(|t| t.kind == TokenKind::Symbol('='))))
    }
    fn at_empty_int_assignment(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Name(n)
            if self.locals.get(n).map(String::as_str) == Some("var:uninit:int"))
            && self.tokens.get(self.cursor + 1).is_some_and(|t| t.kind == TokenKind::Symbol('='))))
    }
    fn empty_int_assignment_start(&mut self) -> R {
        if self.pending_int_assignment.is_some() {
            return Err(Fault::Syntax("int 賦值邊界無效".into()));
        }
        let name = self.take_name()?;
        if self.locals.get(&name).map(String::as_str) != Some("var:uninit:int") {
            return Err(Fault::Syntax(format!("{name} 不是未初始化 var int")));
        }
        self.expect("=")?;
        // RHS 解析期間仍維持未初始化，避免 n = n 或間接讀取自身。
        // 只有完整受檢運算式成功後，finish 才提交初始化狀態。
        self.pending_int_assignment = Some((name.clone(), true));
        self.emit(&format!("v_{name} = "))
    }
    fn int_assignment_start(&mut self) -> R {
        if self.pending_int_assignment.is_some() {
            return Err(Fault::Syntax("int 賦值邊界無效".into()));
        }
        let name = self.take_name()?;
        let kind = self.locals.get(&name).map(String::as_str);
        if kind != Some("var:int") {
            return Err(Fault::Syntax(format!("{name} 不是可變 int 區域名稱")));
        }
        self.expect("=")?;
        self.pending_int_assignment = Some((name.clone(), false));
        self.emit(&format!("v_{name} = "))
    }
    fn int_assignment_finish(&mut self) -> R {
        let (name, first) = self.pending_int_assignment.take()
            .ok_or_else(|| Fault::Syntax("int 賦值邊界無效".into()))?;
        if first { self.locals.insert(name, "var:int".into()); }
        self.emit(";\n")
    }
    fn at_str_local(&self) -> R {
        let mutable = self.matched_width("var") != 0;
        let declarator = mutable || self.matched_width("const") != 0;
        let head = declarator
            && self.tokens.get(self.cursor + 1).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| t.kind == TokenKind::Symbol(':'))
            && self.tokens.get(self.cursor + 3).is_some_and(|t|
                matches!(&t.kind, TokenKind::Name(n) | TokenKind::Keyword(n) if n == "str"))
            && self.tokens.get(self.cursor + 4).is_some_and(|t| t.kind == TokenKind::Symbol('='));
        let literal = self.tokens.get(self.cursor + 5)
            .is_some_and(|t| matches!(t.kind, TokenKind::StringLiteral(_)));
        let moved = declarator
            && self.tokens.get(self.cursor + 5).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 6).is_some_and(|t| t.kind == TokenKind::Symbol('.'))
            && self.tokens.get(self.cursor + 7).is_some_and(|t|
                matches!(&t.kind, TokenKind::Name(n) | TokenKind::Keyword(n) if n == "move"))
            && self.tokens.get(self.cursor + 8).is_some_and(|t| t.kind == TokenKind::Symbol('('))
            && self.tokens.get(self.cursor + 9).is_some_and(|t| t.kind == TokenKind::Symbol(')'));
        let factory_call = declarator && self.factory_head_at(self.cursor + 5);
        Ok(i64::from(head && (literal || moved || factory_call)))
    }
    fn at_str_assignment(&self) -> R {
        // 由已登錄的字串宣告辨識賦值語句；const 也進入此路徑以明確拒絕。
        Ok(i64::from(matches!(self.token(), TokenKind::Name(name)
                if matches!(self.locals.get(name).map(String::as_str), Some("const-owned:str" | "owned:str" | "moved:str" | "moved:const:str")))
            && self.tokens.get(self.cursor + 1)
                .is_some_and(|t| t.kind == TokenKind::Symbol('='))))
    }
    fn at_conversion(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Name(ref name)
                if self.locals.get(name).is_some_and(|kind| matches!(kind.as_str(),
                    "const-owned:str" | "owned:str" | "borrowed:param:str")
                    || kind.starts_with("borrowed:const:str:")
                    || kind.starts_with("borrowed:var:str:")))
            && self.tokens.get(self.cursor + 1).is_some_and(|t| t.kind == TokenKind::Symbol('.'))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| matches!(&t.kind, TokenKind::Name(n) if n == "to_int"))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| t.kind == TokenKind::Symbol('('))
            && self.tokens.get(self.cursor + 4).is_some_and(|t| t.kind == TokenKind::Symbol(')'))))
    }
    // 僅將全部實參都屬既有型別化子集、且至少一個實參為
    // 巢狀函式呼叫的普通 int 呼叫導向逐項暫存生成器。
    // 其他一般 int 表達式繼續使用原公開路徑，避免退化。
    fn named_argument_at(&self, index: usize) -> bool {
        self.tokens.get(index).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(index + 1).is_some_and(|t| t.kind == TokenKind::Symbol('='))
    }
    fn typed_call_lookahead(&self, index: &mut usize, depth: usize, has_nested: &mut bool) -> bool {
        if depth >= 32 { return false; }
        if !self.factory_head_at(*index) { return false; }
        *index += if self.tokens.get(*index + 1)
            .is_some_and(|t| t.kind == TokenKind::Symbol('.')) { 4 } else { 2 };
        if self.tokens.get(*index).is_some_and(|t| t.kind == TokenKind::Symbol(')')) {
            *index += 1;
            return true;
        }
        let named_list = self.named_argument_at(*index);
        loop {
            if self.named_argument_at(*index) {
                *has_nested = true; // named arguments also require typed temporaries
                *index += 2;
            }
            if !self.typed_expression_lookahead(index, depth, has_nested) {
                return false;
            }
            match self.tokens.get(*index).map(|t| &t.kind) {
                Some(TokenKind::Symbol(',')) => {
                    *index += 1;
                    if self.tokens.get(*index)
                        .is_some_and(|t| t.kind == TokenKind::Symbol(')')) {
                        if named_list { *index += 1; return true; }
                        return false;
                    }
                }
                Some(TokenKind::Symbol(')')) => {
                    *index += 1;
                    return true;
                }
                _ => return false,
            }
        }
    }
    fn typed_expression_lookahead(&self, index: &mut usize, depth: usize, has_nested: &mut bool) -> bool {
        if depth >= 32 { return false; }
        loop {
            match self.tokens.get(*index).map(|t| &t.kind) {
                Some(TokenKind::Symbol('(')) => {
                    *index += 1;
                    if !self.typed_expression_lookahead(index, depth + 1, has_nested)
                        || !self.tokens.get(*index).is_some_and(|t| t.kind == TokenKind::Symbol(')')) {
                        return false;
                    }
                    *index += 1;
                }
                Some(TokenKind::Integer(_) | TokenKind::StringLiteral(_)) => *index += 1,
                Some(TokenKind::Name(_)) => {
                    // Built-in reads already have dedicated checked emitters;
                    // do not treat their receiver as an imported module.
                    if self.tokens.get(*index).is_some_and(|t| matches!(&t.kind, TokenKind::Name(n) if n == "len"))
                        && self.tokens.get(*index + 1).is_some_and(|t| t.kind == TokenKind::Symbol('('))
                        && self.tokens.get(*index + 2).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
                        && self.tokens.get(*index + 3).is_some_and(|t| t.kind == TokenKind::Symbol(')')) {
                        *index += 4;
                    } else if self.tokens.get(*index).is_some_and(|t|
                        matches!(&t.kind, TokenKind::Name(n) if self.locals.contains_key(n)))
                        && self.tokens.get(*index + 1).is_some_and(|t| t.kind == TokenKind::Symbol('.'))
                        && self.tokens.get(*index + 2).is_some_and(|t| matches!(&t.kind, TokenKind::Name(n) if n == "to_int"))
                        && self.tokens.get(*index + 3).is_some_and(|t| t.kind == TokenKind::Symbol('('))
                        && self.tokens.get(*index + 4).is_some_and(|t| t.kind == TokenKind::Symbol(')')) {
                        *index += 5;
                    } else if self.factory_head_at(*index) {
                        // Local container methods have the same delimiter grammar,
                        // but their return type and borrow checks are not module signatures.
                        *has_nested = true;
                        if !self.typed_call_lookahead(index, depth + 1, has_nested) {
                            return false;
                        }
                    } else if self.tokens.get(*index + 1)
                        .is_some_and(|t| t.kind == TokenKind::Symbol('.')) {
                        if self.tokens.get(*index + 2).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
                            && !self.tokens.get(*index + 3).is_some_and(|t| t.kind == TokenKind::Symbol('(')) {
                            *index += 3;
                        } else {
                            if !self.tokens.get(*index + 2).is_some_and(|t|
                                matches!(&t.kind, TokenKind::Name(n) | TokenKind::Keyword(n)
                                    if n == "move"))
                                || !self.tokens.get(*index + 3)
                                    .is_some_and(|t| t.kind == TokenKind::Symbol('('))
                                || !self.tokens.get(*index + 4)
                                    .is_some_and(|t| t.kind == TokenKind::Symbol(')')) {
                                return false;
                            }
                            *index += 5;
                        }
                    } else {
                        *index += 1;
                    }
                }
                _ => return false,
            }
            if !self.tokens.get(*index).is_some_and(|t|
                matches!(t.kind, TokenKind::Symbol('+' | '-' | '*' | '/'))) {
                return true;
            }
            *index += 1;
        }
    }
    fn at_typed_int_call(&self) -> R {
        let mut position = self.cursor;
        let mut has_nested = false;
        Ok(i64::from(self.typed_call_lookahead(&mut position, 0, &mut has_nested)
            && has_nested))
    }
    fn typed_int_call(&mut self) -> R {
        let name = self.take_factory_name()?;
        self.typed_factory_call(&name, Some("int"))
    }
    fn at_call(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Name(_))
            && self.tokens.get(self.cursor + 1).is_some_and(|token|
                token.kind == TokenKind::Symbol('('))))
    }
    fn at_module_call(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Name(_))
            && self.tokens.get(self.cursor + 1).is_some_and(|t| t.kind == TokenKind::Symbol('.'))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| t.kind == TokenKind::Symbol('('))))
    }
    fn at_field(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Name(_))
            && self.tokens.get(self.cursor + 1).is_some_and(|t| t.kind == TokenKind::Symbol('.'))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && !self.tokens.get(self.cursor + 3).is_some_and(|t| t.kind == TokenKind::Symbol('('))))
    }
    fn at_field_write(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Name(_))
            && self.tokens.get(self.cursor + 1).is_some_and(|t| t.kind == TokenKind::Symbol('.'))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| t.kind == TokenKind::Symbol('='))))
    }
    fn at_list_local(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Keyword(k) if k == "var")
            && self.tokens.get(self.cursor + 1).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| t.kind == TokenKind::Symbol(':'))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| matches!(&t.kind, TokenKind::Name(k) | TokenKind::Keyword(k) if k == "list"))))
    }
    fn at_nested_list_local(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Keyword(k) if k == "var")
            && self.tokens.get(self.cursor + 1).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| t.kind == TokenKind::Symbol(':'))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| matches!(&t.kind, TokenKind::Name(k) | TokenKind::Keyword(k) if k == "list"))
            && self.tokens.get(self.cursor + 4).is_some_and(|t| t.kind == TokenKind::Symbol('['))
            && self.tokens.get(self.cursor + 5).is_some_and(|t| matches!(&t.kind, TokenKind::Name(k) | TokenKind::Keyword(k) if k == "list"))))
    }
    fn at_nested_dict_local(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Keyword(k) if k == "var")
            && self.tokens.get(self.cursor + 1).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| t.kind == TokenKind::Symbol(':'))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| matches!(&t.kind, TokenKind::Name(k) | TokenKind::Keyword(k) if k == "dict"))
            && self.tokens.get(self.cursor + 4).is_some_and(|t| t.kind == TokenKind::Symbol('{'))
            && self.tokens.get(self.cursor + 5).is_some_and(|t| matches!(&t.kind, TokenKind::Name(k) | TokenKind::Keyword(k) if k == "str"))
            && self.tokens.get(self.cursor + 7).is_some_and(|t| matches!(&t.kind, TokenKind::Name(k) | TokenKind::Keyword(k) if k == "list"))))
    }
    fn at_dict_local(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Keyword(k) if k == "var")
            && self.tokens.get(self.cursor + 1).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| t.kind == TokenKind::Symbol(':'))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| matches!(&t.kind, TokenKind::Name(k) | TokenKind::Keyword(k) if k == "dict"))))
    }
    fn at_dict_borrow(&self) -> R {
        let Some(Token { kind: TokenKind::Name(owner), .. }) = self.tokens.get(self.cursor + 1) else {
            return Ok(0);
        };
        Ok(i64::from(self.matched_width("with") != 0
            && matches!(self.locals.get(owner).map(String::as_str),
                Some("dict:str:int" | "dict:str:list:int"))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| t.kind == TokenKind::Symbol('['))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| matches!(t.kind, TokenKind::StringLiteral(_)))
            && self.tokens.get(self.cursor + 4).is_some_and(|t| t.kind == TokenKind::Symbol(']'))))
    }
    fn at_len(&self) -> R {
        Ok(i64::from(!self.imported_functions.contains_key("len") && self.matched_width("len") != 0
            && self.tokens.get(self.cursor + 1).is_some_and(|t| t.kind == TokenKind::Symbol('('))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| matches!(t.kind, TokenKind::Name(_)))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| t.kind == TokenKind::Symbol(')'))))
    }
    fn at_list_append(&self) -> R { self.at_list_method("append", false) }
    fn at_list_pop(&self) -> R { self.at_list_method("pop", true) }
    fn at_dict_set(&self) -> R { self.at_list_method("set", false) }
    fn at_list_method(&self, method: &str, closed: bool) -> R {
        let head = matches!(self.token(), TokenKind::Name(_))
            && self.tokens.get(self.cursor + 1).is_some_and(|t| t.kind == TokenKind::Symbol('.'))
            && self.tokens.get(self.cursor + 2).is_some_and(|t| matches!(&t.kind, TokenKind::Name(n) if n == method))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| t.kind == TokenKind::Symbol('('));
        let close = !closed || self.tokens.get(self.cursor + 4).is_some_and(|t| t.kind == TokenKind::Symbol(')'));
        Ok(i64::from(head && close))
    }
    fn expect(&mut self, text: &str) -> R {
        let width = self.matched_width(text);
        if width == 0 { return Err(Fault::Syntax(format!("預期 {text}"))); }
        self.cursor += width;
        Ok(0)
    }
    fn emit(&mut self, text: &str) -> R {
        self.output.push_str(text);
        Ok(0)
    }
    fn name(&mut self) -> R {
        let name = self.take_name()?;
        self.emit_name(&name)
    }
    fn take_name(&mut self) -> Result<String, Fault> {
        let TokenKind::Name(name) = self.token() else {
            return Err(Fault::Syntax("預期函式名稱".into()));
        };
        let name = name.clone();
        self.cursor += 1;
        Ok(name)
    }
    fn emit_name(&mut self, name: &str) -> R {
        let ident = match &self.module {
            Some(module) => format!("v_{module}_{name}"),
            None => format!("v_{name}"),
        };
        self.emit(&ident)
    }
    fn struct_ident(&self, name: &str) -> String {
        self.module.as_ref().map_or_else(|| format!("S_{name}"), |module| format!("S_{module}_{name}"))
    }
    fn structure(&mut self) -> R {
        let name = self.take_name()?;
        if self.imports.contains(&name) || self.imported_functions.contains_key(&name) {
            return Err(Fault::Syntax(format!("匯入名稱已宣告 {name}")));
        }
        if self.structures.contains_key(&name) { return Err(Fault::Syntax(format!("重複結構 {name}"))); }
        self.structures.insert(name.clone(), Vec::new());
        self.current_structure = Some(name.clone());
        let ident = self.struct_ident(&name);
        self.emit(&ident)
    }
    fn field(&mut self) -> R {
        let name = self.take_name()?;
        let Some(structure) = self.current_structure.as_ref() else {
            return Err(Fault::Syntax("欄位不在結構中".into()));
        };
        if self.structures.get(structure).expect("目前結構已登錄").iter().any(|(field, _)| field == &name)
            || self.pending_field.as_ref() == Some(&name) {
            return Err(Fault::Syntax(format!("重複欄位 {name}")));
        }
        self.pending_field = Some(name.clone());
        self.emit(&format!("f_{name}: i64"))
    }
    fn field_default(&mut self) -> R {
        let TokenKind::Integer(raw) = self.token() else { return Err(Fault::Syntax("int 欄位需要整數預設值".into())); };
        let value = crate::syntax_shared::integer_i64(raw)
            .map_err(|_| Fault::Syntax("整數常值無效".into()))?;
        self.cursor += 1;
        let field = self.pending_field.take().ok_or_else(|| Fault::Syntax("欄位預設值邊界無效".into()))?;
        let structure = self.current_structure.as_ref().expect("目前結構已登錄");
        self.structures.get_mut(structure).expect("目前結構已登錄").push((field, value));
        Ok(0)
    }
    fn finish_structure(&mut self) -> R {
        if self.pending_field.is_some() { return Err(Fault::Syntax("欄位缺少預設值".into())); }
        self.current_structure.take().ok_or_else(|| Fault::Syntax("結構邊界無效".into()))?;
        Ok(0)
    }
    fn module_import(&mut self) -> R {
        if self.module.is_none() {
            self.expect("host")?;
            if !self.imports.insert("host".into()) { return Err(Fault::Syntax("重複匯入 host".into())); }
            return Ok(0);
        }
        let start = self.tokens[self.cursor - 1].start;
        let header = self.import_headers.remove(&start)
            .ok_or_else(|| Fault::Syntax("缺少已解析的匯入宣告".into()))?;
        if self.imports.contains(&header.local) || self.imported_functions.contains_key(&header.local) {
            return Err(Fault::Syntax(format!("重複匯入 {}", header.local)));
        }
        if let Some(member) = header.member {
            let key = (header.module, member);
            if !self.external_functions.contains_key(&key) {
                return Err(Fault::Syntax(format!("找不到可匯入的公開函式 {}.{}", key.0, key.1)));
            }
            self.imported_functions.insert(header.local, key);
        } else {
            self.imports.insert(header.local);
        }
        self.cursor += self.tokens[self.cursor..].partition_point(|t| t.start < header.end);
        Ok(0)
    }
    fn function(&mut self) -> R {
        let name = self.take_name()?;
        if self.imports.contains(&name) || self.imported_functions.contains_key(&name) {
            return Err(Fault::Syntax(format!("匯入名稱已宣告 {name}")));
        }
        if self.functions.contains_key(&name) {
            return Err(Fault::Syntax(format!("重複函式 {name}")));
        }
        self.functions.insert(name.clone(), Vec::new());
        self.function_param_kinds.insert(name.clone(), Vec::new());
        self.function_param_modes.insert(name.clone(), Vec::new());
        self.function_return_kinds.insert(name.clone(), "int".into());
        self.current_function = Some(name.clone());
        self.emit_name(&name)
    }
    fn parameter(&mut self) -> R {
        let name = self.take_name()?;
        let Some(function) = self.current_function.as_ref() else {
            return Err(Fault::Syntax("參數不在函式中".into()));
        };
        let parameters = self.functions.get_mut(function).expect("目前函式已登錄");
        if parameters.contains(&name) {
            return Err(Fault::Syntax(format!("重複參數 {name}")));
        }
        parameters.push(name.clone());
        self.pending_parameter = Some(name.clone());
        // Parameters are lexical bindings, not module exports. Every str
        // operation (conversion, move, len, return) uses the same local name.
        self.emit(&format!("v_{name}"))
    }
    fn parameter_is_moved_later(&self, name: &str) -> bool {
        let Some(open) = self.tokens[self.cursor..].iter().position(|token|
            token.kind == TokenKind::Symbol('{')).map(|offset| self.cursor + offset) else {
            return false;
        };
        let mut depth = 0usize;
        let mut index = open;
        while index < self.tokens.len() {
            match self.tokens[index].kind {
                TokenKind::Symbol('{') => depth += 1,
                TokenKind::Symbol('}') => {
                    depth = depth.saturating_sub(1);
                    if depth == 0 { break; }
                }
                _ => {}
            }
            if matches!(&self.tokens[index].kind, TokenKind::Name(candidate) if candidate == name)
                && self.tokens.get(index + 1).is_some_and(|token| token.kind == TokenKind::Symbol('.'))
                && self.tokens.get(index + 2).is_some_and(|token|
                    matches!(&token.kind, TokenKind::Name(method) | TokenKind::Keyword(method)
                        if method == "move"))
                && self.tokens.get(index + 3).is_some_and(|token| token.kind == TokenKind::Symbol('('))
                && self.tokens.get(index + 4).is_some_and(|token| token.kind == TokenKind::Symbol(')')) {
                return true;
            }
            index += 1;
        }
        false
    }
    fn parameter_type(&mut self) -> R {
        let name = self.pending_parameter.take()
            .ok_or_else(|| Fault::Syntax("參數型別邊界無效".into()))?;
        let function = self.current_function.clone()
            .ok_or_else(|| Fault::Syntax("參數型別不在函式中".into()))?;
        if self.matched_width("str") != 0 {
            self.expect("str")?;
            // 唯讀 str 形參依 P15.6 預設借用；只有函式本體對該形參
            // 明確 move 時才建立擁有型 ABI。返回型別不改變實參模式。
            let owned = self.parameter_is_moved_later(&name);
            self.function_param_kinds.get_mut(&function).expect("函式參數型別已登錄")
                .push("str".into());
            self.function_param_modes.get_mut(&function).expect("函式參數模式已登錄")
                .push(if owned { "owned" } else { "borrow" }.into());
            self.locals.insert(name, if owned { "const-owned:str" } else { "borrowed:param:str" }.into());
            self.emit(if owned { ": String" } else { ": &str" })
        } else {
            self.expect("int")?;
            self.function_param_kinds.get_mut(&function).expect("函式參數型別已登錄")
                .push("int".into());
            self.function_param_modes.get_mut(&function).expect("函式參數模式已登錄")
                .push("copy".into());
            self.emit(": i64")
        }
    }
    fn value(&mut self) -> R {
        if self.at_text_index() { return self.text_byte(); }
        self.integer_name()
    }
    fn integer_name(&mut self) -> R {
        let name = self.take_name()?;
        let parameter_kind = self.current_function.as_ref().and_then(|function| {
            self.functions.get(function)?.iter().position(|candidate| candidate == &name)
                .and_then(|index| self.function_param_kinds.get(function)?.get(index))
        }).map(String::as_str);
        let parameter = parameter_kind == Some("int");
        let local_int = matches!(self.locals.get(&name).map(String::as_str), Some("int" | "var:int" | "const:int"));
        if !parameter && !local_int {
            return Err(Fault::Syntax(format!("{name} 不是可用的 int 名稱")));
        }
        self.emit(&format!("v_{name}"))
    }
    fn mark_return(&mut self, kind: &str) -> R {
        let name = self.current_function.as_ref().ok_or_else(|| Fault::Syntax("缺少函式".into()))?;
        if name == "main" { return Err(Fault::Syntax("main 必須回傳 int".into())); }
        self.function_return_kinds.insert(name.clone(), kind.to_owned());
        Ok(0)
    }
    fn mark_str_return(&mut self) -> R { self.mark_return("str") }
    fn mark_bool_return(&mut self) -> R { self.mark_return("bool") }
    fn returns(&self, kind: &str) -> R {
        Ok(i64::from(self.current_function.as_ref()
            .and_then(|name| self.function_return_kinds.get(name)).is_some_and(|k| k == kind)))
    }
    fn is_str_return(&self) -> R { self.returns("str") }
    fn is_bool_return(&self) -> R { self.returns("bool") }
    fn open_negations(&mut self) -> R {
        let start = self.cursor;
        self.expect("not")?;
        while self.matched_width("not") != 0 {
            self.cursor += 1;
        }
        let count = self.cursor - start;
        self.pending_negations.push(count);
        for _ in 0..count { self.output.push_str("!("); }
        Ok(0)
    }
    fn close_negations(&mut self) -> R {
        let count = self.pending_negations.pop()
            .ok_or_else(|| Fault::Syntax("否定前綴邊界無效".into()))?;
        for _ in 0..count { self.output.push(')'); }
        Ok(0)
    }
    fn at_bool_group_or_call(&self) -> R {
        let mut open = self.cursor;
        if self.matched_width("(") == 0 {
            if !self.factory_head_at(open) { return Ok(0); }
            open += if self.tokens[open + 1].kind == TokenKind::Symbol('.') { 3 } else { 1 };
        }
        // 若括號後仍接數值運算或比較，交回原有整數運算式。
        let mut depth = 0usize;
        for (offset, token) in self.tokens[open..].iter().enumerate() {
            match token.kind {
                TokenKind::Symbol('(') => depth += 1,
                TokenKind::Symbol(')') => {
                    depth -= 1;
                    if depth == 0 {
                        let numeric = self.tokens.get(open + offset + 1).is_some_and(|next|
                            matches!(next.kind, TokenKind::Symbol('+' | '-' | '*' | '/' | '<' | '>' | '=' | '!')));
                        return Ok(i64::from(!numeric));
                    }
                }
                _ => {}
            }
        }
        Ok(0)
    }
    fn bool_call(&mut self) -> R {
        let target = self.take_factory_name()?;
        self.typed_factory_call(&target, Some("bool"))
    }
    fn str_return_statement(&mut self) -> R {
        if self.is_str_return()? == 0 {
            return Err(Fault::Syntax("此函式必須回傳 int".into()));
        }
        if !self.while_scopes.is_empty() || !self.pending_matches.is_empty()
            || !self.pending_tries.is_empty() || !self.pending_list_borrows.is_empty()
            || self.pending_dict_borrow.is_some() {
            return Err(Fault::Syntax("str 返回暫不支援未收斂控制流程或借用".into()));
        }
        if let Some(scope) = self.pending_if_scopes.last_mut() { scope.returned = true; }
        self.expect("return")?;
        match self.token() {
            TokenKind::StringLiteral(value) => {
                let value = value.clone();
                self.cursor += 1;
                self.emit(&format!("Ok(String::from({value:?}))\n"))
            }
            TokenKind::Name(name) => {
                let name = name.clone();
                if self.factory_head_at(self.cursor) {
                    let function = self.take_factory_name()?;
                    self.emit("Ok(")?;
                    self.str_factory_call(&function)?;
                    return self.emit(")\n");
                }
                let moved_kind = match self.locals.get(&name).map(String::as_str) {
                    Some("owned:str") => "moved:str",
                    Some("const-owned:str") => "moved:const:str",
                    _ => return Err(Fault::Syntax(format!("{name} 不是可返回的擁有字串"))),
                };
                self.cursor += 1;
                self.expect(".")?;
                self.expect("move")?;
                self.expect("(")?;
                self.expect(")")?;
                self.locals.insert(name.clone(), moved_kind.into());
                self.emit(&format!("Ok(v_{name})\n"))
            }
            _ => Err(Fault::Syntax("str 返回需要字串常值或明確 move".into())),
        }
    }
    fn finish_function(&mut self) -> R {
        if !self.pending_negations.is_empty() { return Err(Fault::Syntax("否定前綴邊界無效".into())); }
        if !self.while_scopes.is_empty() { return Err(Fault::Syntax("while 邊界無效".into())); }
        if self.pending_int_local.is_some() { return Err(Fault::Syntax("未完成 int 區域宣告".into())); }
        if self.pending_int_assignment.is_some() { return Err(Fault::Syntax("未完成 int 賦值".into())); }
        self.current_function.take().ok_or_else(|| Fault::Syntax("函式邊界無效".into()))?;
        self.locals.clear();
        self.alias_last_use.clear();
        self.pending_local = None;
        self.pending_constructor = None;
        self.constructor_fields.clear();
        self.list_items = 0;
        self.nested_rows = 0;
        self.nested_items = 0;
        self.dict_items = 0;
        self.dict_keys.clear();
        self.pending_list_borrows.clear();
        self.pending_dict_borrow = None;
        self.pending_list_append = None;
        self.pending_dict_set = None;
        self.pending_matches.clear();
        self.pending_if_scopes.clear();
        self.pending_tries.clear();
        Ok(0)
    }
    fn if_has_continuation(&self) -> R {
        // 自舉第一批允許 fallthrough if，但不能把終端 return 路徑誤當成合流。
        // 從 if 的詞彙起點尋找兩個完整的 {}，包括巢狀括號。
        if self.matched_width("if") == 0 { return Ok(0); }
        let Some(start) = (self.cursor..self.tokens.len())
            .find(|&i| self.tokens[i].kind == TokenKind::Symbol('{')) else {
            return Ok(0);
        };
        let matching_end = |opening: usize| -> Option<usize> {
            let mut depth = 0usize;
            for i in opening..self.tokens.len() {
                match self.tokens[i].kind {
                    TokenKind::Symbol('{') => depth += 1,
                    TokenKind::Symbol('}') => {
                        depth = depth.checked_sub(1)?;
                        if depth == 0 { return Some(i); }
                    }
                    _ => {}
                }
            }
            None
        };
        let Some(then_end) = matching_end(start) else { return Ok(0); };
        let Some(else_token) = self.tokens.get(then_end + 1) else { return Ok(0); };
        if !matches!(&else_token.kind, TokenKind::Keyword(s) | TokenKind::Name(s) if s == "else") {
            return Ok(i64::from(!matches!(else_token.kind, TokenKind::Symbol('}') | TokenKind::End)));
        }
        if !self.tokens.get(then_end + 2).is_some_and(|t| t.kind == TokenKind::Symbol('{')) {
            return Ok(0);
        }
        let Some(else_end) = matching_end(then_end + 2) else { return Ok(0); };
        Ok(i64::from(self.tokens.get(else_end + 1).is_some_and(|next|
            !matches!(next.kind, TokenKind::Symbol('}') | TokenKind::End))))
    }
    fn while_scope_start(&mut self) -> R {
        if self.while_scopes.len() >= 32 {
            return Err(Fault::Syntax("while 巢狀超過安全上限".into()));
        }
        // actions 只在本層末尾接受 break／continue。巢狀迴圈的
        // break 不會關閉本層回邊；條件內的借用讀取也屬下輪。
        let mut depth = 0usize;
        let mut back_edge = Some(self.cursor);
        for i in self.cursor..self.tokens.len() {
            match self.tokens[i].kind {
                TokenKind::Symbol('{') => depth += 1,
                TokenKind::Symbol('}') if depth == 1 => {
                    if matches!(&self.tokens[i - 1].kind,
                        TokenKind::Keyword(word) if word == "break") {
                        back_edge = None;
                    }
                    break;
                }
                TokenKind::Symbol('}') => depth = depth.saturating_sub(1),
                _ => {}
            }
        }
        self.while_scopes.push(LoopScope { outer: self.locals.clone(), back_edge });
        Ok(0)
    }
    fn while_scope_finish(&mut self) -> R {
        let outer = self.while_scopes.pop()
            .ok_or_else(|| Fault::Syntax("while 外層作用域缺失".into()))?.outer;
        for (name, kind) in &outer {
            if self.locals.get(name) != Some(kind) {
                let moved_owner = matches!(kind.as_str(), "owned:str" | "const-owned:str")
                    && matches!(self.locals.get(name).map(String::as_str),
                        Some("moved:str" | "moved:const:str"));
                if moved_owner {
                    return Err(Fault::Syntax(format!(
                        "while 每輪的 {name} 移交後必須在離開本體前重新初始化")));
                }
                return Err(Fault::Syntax(format!(
                    "while 外層名稱 {name} 資源狀態無法安全合流")));
            }
        }
        // Restore only the immediately enclosing loop's lexical map.
        // An outer loop remains active even after its inner loop has closed.
        self.locals = outer;
        Ok(0)
    }
    fn begin_if_scope(&mut self, continuing: bool) -> R {
        self.pending_if_scopes.push(IfScope {
            outer: self.locals.clone(), then_exit: None, returned: false, continuing,
        });
        Ok(0)
    }
    fn if_scope_start(&mut self) -> R { self.begin_if_scope(false) }
    fn if_flow_scope_start(&mut self) -> R { self.begin_if_scope(true) }
    fn if_flow_return(&mut self) -> R {
        let scope = self.pending_if_scopes.last_mut()
            .ok_or_else(|| Fault::Syntax("提前返回缺少所在分支".into()))?;
        scope.returned = true;
        self.emit("return ")
    }
    fn if_scope_else(&mut self) -> R {
        let scope = self.pending_if_scopes.last_mut()
            .ok_or_else(|| Fault::Syntax("if 分支邊界無效".into()))?;
        if scope.then_exit.is_some() { return Err(Fault::Syntax("if 分支重複切換".into())); }
        scope.then_exit = Some((std::mem::replace(&mut self.locals, scope.outer.clone()), scope.returned));
        scope.returned = false;
        Ok(0)
    }
    fn if_scope_finish(&mut self) -> R {
        let scope = self.pending_if_scopes.pop()
            .ok_or_else(|| Fault::Syntax("if 分支邊界無效".into()))?;
        let (completed_then, then_returned) = scope.then_exit
            .ok_or_else(|| Fault::Syntax("if 缺少 else 分支".into()))?;
        let outer_locals = scope.outer;
        if then_returned && scope.returned {
            // 兩臂皆已返回，內層持有者無須傳到不存在的合流點。
            if scope.continuing { return Err(Fault::Syntax("兩臂已返回，之後的語句不可達".into())); }
            self.locals = outer_locals;
            if let Some(parent) = self.pending_if_scopes.last_mut() { parent.returned = true; }
            return Ok(0);
        }
        if then_returned || scope.returned {
            let mut surviving = if then_returned { std::mem::take(&mut self.locals) } else { completed_then };
            surviving.retain(|name, _| outer_locals.contains_key(name));
            for (name, kind) in &outer_locals {
                if matches!(kind.as_str(), "owned:str" | "const-owned:str")
                    && surviving.get(name).is_some_and(|new| new.starts_with("moved:")) {
                    return Err(Fault::Syntax(format!("if 續行分支的 {name} 移交後必須重新初始化")));
                }
            }
            self.locals = surviving;
            return Ok(0);
        }
        let completed_else = self.locals.clone();
        let mut merged = outer_locals.clone();
        for (name, original_kind) in &outer_locals {
            let Some(then_kind) = completed_then.get(name) else {
                return Err(Fault::Syntax(format!("if true 分支遺失外層變數 {name}")));
            };
            let Some(else_kind) = completed_else.get(name) else {
                return Err(Fault::Syntax(format!("if else 分支遺失外層變數 {name}")));
            };
            if then_kind == else_kind {
                let leaves_mutable_owner_moved = original_kind == "owned:str"
                    && then_kind == "moved:str";
                let leaves_immutable_owner_moved = original_kind == "const-owned:str"
                    && then_kind == "moved:const:str";
                if leaves_mutable_owner_moved || leaves_immutable_owner_moved {
                    return Err(Fault::Syntax(format!(
                        "if 各分支的 {name} 移交後必須在合流前重新初始化")));
                }
                merged.insert(name.clone(), then_kind.clone());
                continue;
            }
            // 一臂仍持有舊值、另一臂已移交時，合流後的清理負任是條件式的。
            // 目前私有自舉計畫沒有可交付的逐路徑清理證據，因此不將
            // 這種狀態降成普通 moved，也不允許在合流後才覆寫。
            return Err(Fault::Syntax(format!(
                "if 分支的 {name} 資源狀態無法安全合流")));
        }
        // 分支內的新區域名稱不提升為外層。
        self.locals = merged;
        Ok(0)
    }
    fn try_start(&mut self) -> R {
        // 每個 try 臂以進入前的詞彙環境為基準；區塊內區域不可逃逸到 except／後續語句。
        self.pending_tries.push(PendingTry { handler: false, category: None,
            binding: None, outer_locals: self.locals.clone(), normal_locals: None, flow: None });
        if self.is_bool_return()? != 0 {
            self.emit("match (|| -> Result<bool,Fault> {\n")
        } else {
            self.emit("match (|| -> R {\n")
        }
    }
    fn try_has_continuation(&self) -> R {
        if self.matched_width("try") == 0 { return Ok(0); }
        let matching_end = |opening: usize| -> Option<usize> {
            let mut depth = 0usize;
            for i in opening..self.tokens.len() {
                match self.tokens[i].kind {
                    TokenKind::Symbol('{') => depth += 1,
                    TokenKind::Symbol('}') => {
                        depth = depth.checked_sub(1)?;
                        if depth == 0 { return Some(i); }
                    }
                    _ => {}
                }
            }
            None
        };
        let Some(body_start) = (self.cursor..self.tokens.len())
            .find(|&i| self.tokens[i].kind == TokenKind::Symbol('{')) else { return Ok(0); };
        let Some(body_end) = matching_end(body_start) else { return Ok(0); };
        let Some(handler_start) = (body_end + 1..self.tokens.len())
            .find(|&i| self.tokens[i].kind == TokenKind::Symbol('{')) else { return Ok(0); };
        let Some(handler_end) = matching_end(handler_start) else { return Ok(0); };
        Ok(i64::from(self.tokens.get(handler_end + 1).is_some_and(|next|
            !matches!(next.kind, TokenKind::Symbol('}') | TokenKind::End))))
    }
    fn try_flow_start(&mut self) -> R {
        let id = self.try_flow_sequence;
        self.try_flow_sequence = self.try_flow_sequence.checked_add(1)
            .ok_or_else(|| Fault::Syntax("try 流程編號超出上限".into()))?;
        let uninitialized = self.locals.iter()
            .filter(|(_, kind)| kind.as_str() == "var:uninit:int")
            .map(|(name, _)| name.clone()).collect::<Vec<_>>();
        self.pending_tries.push(PendingTry { handler: false, category: None,
            binding: None, outer_locals: self.locals.clone(), normal_locals: None,
            flow: Some(TryFlow { id, uninitialized: uninitialized.clone(), normal_initialized: Vec::new() }) });
        self.emit(&format!("let __voiles_try_values_{id} = match (|| {{\n"))?;
        for name in uninitialized { self.emit(&format!("let mut v_{name}: i64;\n"))?; }
        Ok(0)
    }
    fn try_handler(&mut self) -> R {
        let Some(pending) = self.pending_tries.last_mut() else {
            return Err(Fault::Syntax("try 邊界無效".into()));
        };
        if pending.handler { return Err(Fault::Syntax("try 處理區塊重複".into())); }
        pending.handler = true;
        pending.normal_locals = Some(self.locals.clone());
        // Rust 生成物的保護臂由封閉 closure 隔離；靜態名稱解析必須同樣隔離。
        self.locals = pending.outer_locals.clone();
        self.emit("})() {\nOk(value) => return Ok(value),\n")
    }
    fn tuple_values(names: &[String]) -> String {
        if names.is_empty() { "()".into() }
        else { format!("({},)", names.iter().map(|name| format!("v_{name}"))
            .collect::<Vec<_>>().join(",")) }
    }
    fn explicit_move_is_blocked(&self, source: &str) -> bool {
        // if／else、match、while、except 處理臂及 with 借用區塊由
        // 各自的狀態合流負責驗證。可續行 try 保護臂只允許移交
        // 該臂內新建的擁有者；進入 try 前已存在的來源可能在重建前
        // 遇到故障，仍須禁止。巢狀 try 也不能藉內層處理臂穿透
        // 任一外層保護臂。終端 try 的兩臂都離開目前函式，故只允許
        // 臂內新建且不逃逸的來源；進入 try 前已有的來源仍維持守門。
        self.argument_loans.iter().any(|frame| frame.contains(source))
            || self.source_is_borrowed(source) || self.pending_tries.iter().any(|pending|
            pending.outer_locals.contains_key(source)
                && (!pending.handler || pending.flow.is_none()))
    }
    fn source_is_borrowed(&self, source: &str) -> bool {
        let shared = format!("borrowed:const:str:{source}");
        let exclusive = format!("borrowed:var:str:{source}");
        self.locals.iter().any(|(alias, kind)|
            (kind == &shared || kind == &exclusive) && self.local_is_used_later(alias))
    }
    fn source_is_exclusively_borrowed(&self, source: &str) -> bool {
        let borrowed = format!("borrowed:var:str:{source}");
        self.locals.iter().any(|(alias, kind)|
            kind == &borrowed && self.local_is_used_later(alias))
    }
    fn local_is_used_later(&self, name: &str) -> bool {
        self.alias_last_use.get(name).is_some_and(|&last| {
            self.cursor <= last || self.while_scopes.iter().any(|scope|
                scope.outer.contains_key(name) && scope.back_edge.is_some_and(|head| head <= last))
        })
    }
    fn record_alias_uses(&mut self, name: &str) {
        // 從借用宣告掃到其詞彙區塊末尾。子區塊可使用外層別名，
        // 相鄰分支與後續函式的同名宣告則具有獨立身分。
        let mut nested = 0usize;
        let mut last = None;
        for (index, token) in self.tokens.iter().enumerate().skip(self.cursor) {
            match &token.kind {
                TokenKind::Symbol('{') => nested += 1,
                TokenKind::Symbol('}') if nested == 0 => break,
                TokenKind::Symbol('}') => nested -= 1,
                TokenKind::Name(candidate) if candidate == name => last = Some(index),
                _ => {}
            }
        }
        self.alias_last_use.remove(name);
        if let Some(index) = last { self.alias_last_use.insert(name.to_owned(), index); }
    }
    fn try_flow_handler(&mut self) -> R {
        let Some(pending) = self.pending_tries.last_mut() else {
            return Err(Fault::Syntax("try 邊界無效".into()));
        };
        if pending.handler { return Err(Fault::Syntax("try 處理區塊重複".into())); }
        pending.handler = true;
        pending.normal_locals = Some(self.locals.clone());
        let flow = pending.flow.as_mut().ok_or_else(|| Fault::Syntax("try 流程邊界無效".into()))?;
        flow.normal_initialized = flow.uninitialized.iter().filter(|name|
            self.locals.get(*name).map(String::as_str) == Some("var:int")).cloned().collect();
        let values = Self::tuple_values(&flow.normal_initialized);
        self.locals = pending.outer_locals.clone();
        self.emit(&format!("Ok({values})\n}})() {{\nOk(values) => values,\n"))
    }
    fn exception_category(&mut self) -> R {
        let (kind, fault) = if self.matched_width("EvaluationError") != 0 {
            (ExceptionKind::Evaluation, "Overflow")
        } else if self.matched_width("TypeConversationError") != 0 {
            (ExceptionKind::Conversion, "Conversion")
        } else {
            return Err(Fault::Syntax("未知的例外型別".into()));
        };
        let Some(pending) = self.pending_tries.last_mut() else {
            return Err(Fault::Syntax("except 型別不在處理區塊中".into()));
        };
        if !pending.handler { return Err(Fault::Syntax("except 型別邊界無效".into())); }
        if pending.category.is_some() { return Err(Fault::Syntax("except 型別重複".into())); }
        pending.category = Some(kind);
        let flow_uninitialized = pending.flow.as_ref().map(|flow| flow.uninitialized.clone());
        self.cursor += 1;
        self.emit(&format!("Err(Fault::{fault}) => {{\n"))?;
        if let Some(names) = flow_uninitialized {
            for name in names { self.emit(&format!("let mut v_{name}: i64;\n"))?; }
        }
        Ok(0)
    }
    fn exception_binding(&mut self) -> R {
        let name = self.take_name()?;
        let Some(pending) = self.pending_tries.last_mut() else {
            return Err(Fault::Syntax("except 綁定不在處理區塊中".into()));
        };
        if !pending.handler { return Err(Fault::Syntax("except 綁定邊界無效".into())); }
        let message = match pending.category {
            Some(ExceptionKind::Evaluation) => "運算失敗",
            Some(ExceptionKind::Conversion) => "整數轉換失敗",
            None => return Err(Fault::Syntax("except 綁定缺少例外型別".into())),
        };
        if pending.binding.is_some() { return Err(Fault::Syntax("except 綁定重複".into())); }
        let previous = self.locals.insert(name.clone(), "error:str".into());
        pending.binding = Some((name.clone(), previous));
        self.emit(&format!("let v_{name}: &'static str = {message:?};\n"))
    }
    fn finish_try(&mut self) -> R {
        let pending = self.pending_tries.pop()
            .ok_or_else(|| Fault::Syntax("try 邊界無效".into()))?;
        if !pending.handler { return Err(Fault::Syntax("try 缺少具型別的 except".into())); }
        if pending.category.is_none() { return Err(Fault::Syntax("try 缺少例外型別".into())); }
        // except 綁定及處理臂內宣告的字串只在處理臂內有效。
        self.locals = pending.outer_locals;
        self.emit("},\nErr(error) => return Err(error),\n}\n")
    }
    fn finish_try_flow(&mut self) -> R {
        let pending = self.pending_tries.pop()
            .ok_or_else(|| Fault::Syntax("try 邊界無效".into()))?;
        if !pending.handler || pending.category.is_none() {
            return Err(Fault::Syntax("try 缺少具型別的 except".into()));
        }
        let normal = pending.normal_locals.ok_or_else(|| Fault::Syntax("try 正常路徑狀態缺失".into()))?;
        let flow = pending.flow.ok_or_else(|| Fault::Syntax("try 流程邊界無效".into()))?;
        let handled = self.locals.clone();
        let mut merged = pending.outer_locals.clone();
        for name in pending.outer_locals.keys() {
            let outer = pending.outer_locals.get(name).map(String::as_str);
            let handled_kind = handled.get(name).map(String::as_str);
            if matches!(outer, Some("owned:str" | "const-owned:str"))
                && matches!(handled_kind, Some("moved:str" | "moved:const:str")) {
                return Err(Fault::Syntax(format!(
                    "except 處理臂的 {name} 移交後必須在合流前重新初始化")));
            }
            if normal.get(name) != handled.get(name) {
                return Err(Fault::Syntax(format!("try／except 的 {name} 資源狀態無法安全合流")));
            }
            if let Some(kind) = normal.get(name) { merged.insert(name.clone(), kind.clone()); }
        }
        let values = Self::tuple_values(&flow.normal_initialized);
        self.emit(&format!("{values}\n}},\nErr(error) => return Err(error),\n}};\n"))?;
        if !flow.normal_initialized.is_empty() {
            let temporaries = flow.normal_initialized.iter()
                .map(|name| format!("__voiles_try_{name}_{}", flow.id)).collect::<Vec<_>>();
            self.emit(&format!("let {} = __voiles_try_values_{};\n",
                Self::tuple_values(&temporaries), flow.id))?;
            for (name, temporary) in flow.normal_initialized.iter().zip(temporaries) {
                self.emit(&format!("v_{name} = v_{temporary};\n"))?;
            }
        }
        self.locals = merged;
        Ok(0)
    }
    fn unsupported_try_flow(&self) -> R {
        Err(Fault::Syntax("try／except 後續合流目前只接受直線 int／str 區域語句".into()))
    }
    fn conversion(&mut self) -> R {
        let name = self.take_name()?;
        let owner = matches!(self.locals.get(&name).map(String::as_str),
            Some("const-owned:str" | "owned:str"));
        if !self.locals.get(&name).is_some_and(|kind| matches!(kind.as_str(),
            "const-owned:str" | "owned:str" | "borrowed:param:str") || kind.starts_with("borrowed:const:str:")
                || kind.starts_with("borrowed:var:str:")) {
            return Err(Fault::Syntax("to_int 需要 str 區域名稱".into()));
        }
        if owner && self.source_is_borrowed(&name) {
            return Err(Fault::Syntax(format!("{name} 仍被借用，不能直接讀取原持有者")));
        }
        self.expect(".")?;
        self.expect("to_int")?;
        self.expect("(")?;
        self.expect(")")?;
        self.emit(&format!("v_{name}.parse::<i64>().map_err(|_| Fault::Conversion)?"))
    }
    fn str_assignment(&mut self) -> R {
        let name = self.take_name()?;
        if !matches!(self.locals.get(&name).map(String::as_str), Some("owned:str" | "moved:str")) {
            return Err(Fault::Syntax(format!("{name} 不是可變的擁有字串")));
        }
        if self.source_is_borrowed(&name) {
            return Err(Fault::Syntax(format!("{name} 仍有有效借用，不能覆寫原持有者")));
        }
        self.expect("=")?;
        match self.token() {
            TokenKind::StringLiteral(value) => {
                let value = value.clone();
                self.cursor += 1;
                // moved:str 可重新初始化；既有 owner 則先建立新字串，再釋放舊值。
                self.locals.insert(name.clone(), "owned:str".into());
                self.emit(&format!("v_{name} = String::from({value:?});\n"))
            }
            TokenKind::Name(source) => {
                let source = source.clone();
                if self.factory_head_at(self.cursor) {
                    let function = self.take_factory_name()?;
                    self.emit(&format!("v_{name} = "))?;
                    self.str_factory_call(&function)?;
                    // 若來源透過 target.move() 轉移，Rust 允許在呼叫後重新初始化 target。
                    self.locals.insert(name.clone(), "owned:str".into());
                    return self.emit(";\n");
                }
                if source == name {
                    return Err(Fault::Syntax("字串不能以自身作為 move 來源".into()));
                }
                if !matches!(self.locals.get(&source).map(String::as_str), Some("owned:str" | "const-owned:str")) {
                    return Err(Fault::Syntax(format!("{source} 不是可移交的擁有字串")));
                }
                // 直線路徑及可在合流前重建來源的 if 分支共用守門。
                if self.explicit_move_is_blocked(&source) {
                    return Err(Fault::Syntax("字串移交暫不允許跨控制流程或有效借用".into()));
                }
                self.cursor += 1;
                self.expect(".")?;
                self.expect("move")?;
                self.expect("(")?;
                self.expect(")")?;
                let moved_kind = if self.locals.get(&source).map(String::as_str) == Some("const-owned:str") {
                    "moved:const:str"
                } else {
                    "moved:str"
                };
                self.locals.insert(source.clone(), moved_kind.into());
                self.locals.insert(name.clone(), "owned:str".into());
                // 目標先前有效：Rust 賦值釋放其舊 String；已移交則重新取得所有權。
                self.emit(&format!("v_{name} = v_{source};\n"))
            }
            _ => Err(Fault::Syntax("str 重新賦值需要字串常值或明確 move".into())),
        }
    }
    // A qualified factory head is distinct from the explicit receiver.move().
    fn factory_head_at(&self, index: usize) -> bool {
        if !self.tokens.get(index).is_some_and(|t| matches!(t.kind, TokenKind::Name(_))) {
            return false;
        }
        self.tokens.get(index + 1).is_some_and(|t| t.kind == TokenKind::Symbol('('))
            || (self.tokens.get(index + 1).is_some_and(|t| t.kind == TokenKind::Symbol('.'))
                && self.tokens.get(index + 2).is_some_and(|t|
                    matches!(&t.kind, TokenKind::Name(n) if n != "move"))
                && self.tokens.get(index + 3).is_some_and(|t| t.kind == TokenKind::Symbol('(')))
    }
    fn take_factory_name(&mut self) -> Result<String, Fault> {
        let name = self.take_name()?;
        if self.matched_width(".") != 0 {
            self.expect(".")?;
            let member = self.take_name()?;
            if !self.imports.contains(&name) { return Err(Fault::Syntax(format!("未匯入模組 {name}"))); }
            Ok(format!("{name}.{member}"))
        } else if let Some((module, member)) = self.imported_functions.get(&name) {
            Ok(format!("{module}.{member}"))
        } else {
            Ok(name)
        }
    }
    fn str_factory_call(&mut self, function: &str) -> R {
        self.typed_factory_call(function, Some("str"))
    }
    fn typed_factory_call(&mut self, function: &str, return_kind: Option<&str>) -> R {
        // 遞迴深度不能依賴 Rust 執行緒堆疊無限成長。
        if self.str_factory_depth >= 32 {
            return Err(Fault::Syntax("str 返回函式巢狀呼叫超過 32 層".into()));
        }
        self.str_factory_depth += 1;
        self.argument_loans.push(BTreeSet::new());
        let result = self.typed_factory_call_inner(function, return_kind);
        self.argument_loans.pop();
        self.str_factory_depth -= 1;
        result
    }
    fn require_int_operand(&mut self, kind: &FactoryArgumentKind) -> Result<(), Fault> {
        match kind {
            FactoryArgumentKind::Int => Ok(()),
            FactoryArgumentKind::Str | FactoryArgumentKind::StrBorrow => {
                Err(Fault::Syntax("算術運算元必須為 int".into()))
            }
            FactoryArgumentKind::Call(name) => {
                // The primary's outer call is the most recently completed call.
                let call = self.str_factory_calls.last_mut()
                    .filter(|call| &call.name == name)
                    .ok_or_else(|| Fault::Syntax("算術呼叫返回來源不一致".into()))?;
                call.return_kind = Some("int".into());
                Ok(())
            }
        }
    }
    fn typed_argument_expression(&mut self, depth: usize) -> Result<FactoryArgumentKind, Fault> {
        let mut kind = self.typed_argument_product(depth)?;
        while self.matched_width("+") != 0 || self.matched_width("-") != 0 {
            self.require_int_operand(&kind)?;
            let op = if self.matched_width("+") != 0 { "+" } else { "-" };
            self.expect(op)?;
            self.emit(if op == "+" { ".checked_add(" } else { ".checked_sub(" })?;
            let right = self.typed_argument_product(depth)?;
            self.require_int_operand(&right)?;
            self.emit(").ok_or(Fault::Overflow)?")?;
            kind = FactoryArgumentKind::Int;
        }
        Ok(kind)
    }
    fn typed_argument_product(&mut self, depth: usize) -> Result<FactoryArgumentKind, Fault> {
        let mut kind = self.typed_argument_primary(depth)?;
        while self.matched_width("*") != 0 || self.matched_width("/") != 0 {
            self.require_int_operand(&kind)?;
            let op = if self.matched_width("*") != 0 { "*" } else { "/" };
            self.expect(op)?;
            self.emit(if op == "*" { ".checked_mul(" } else { ".checked_div(" })?;
            let right = self.typed_argument_primary(depth)?;
            self.require_int_operand(&right)?;
            self.emit(").ok_or(Fault::Overflow)?")?;
            kind = FactoryArgumentKind::Int;
        }
        Ok(kind)
    }
    fn typed_argument_primary(&mut self, depth: usize) -> Result<FactoryArgumentKind, Fault> {
        if depth >= 32 {
            return Err(Fault::Syntax("型別化實參運算式巢狀超過安全上限".into()));
        }
        if self.matched_width("(") != 0 {
            self.expect("(")?;
            self.emit("(")?;
            let kind = self.typed_argument_expression(depth + 1)?;
            self.require_int_operand(&kind)?;
            self.expect(")")?;
            self.emit(")")?;
            return Ok(FactoryArgumentKind::Int);
        }
        if self.at_text_index() {
            self.text_byte()?;
            return Ok(FactoryArgumentKind::Int);
        }
        if self.at_conversion()? != 0 {
            self.conversion()?;
            return Ok(FactoryArgumentKind::Int);
        }
        if self.at_len()? != 0 {
            self.list_len()?;
            return Ok(FactoryArgumentKind::Int);
        }
        if self.at_field()? != 0 {
            self.field_value()?;
            return Ok(FactoryArgumentKind::Int);
        }
        // Resolve local receivers before qualified function heads. The ordinary
        // emitter's borrow guards remain authoritative; pending mutation frames
        // cannot be nested until their rollback and evaluation order are proven.
        let local_receiver = matches!(self.token(), TokenKind::Name(n) if self.locals.contains_key(n));
        if local_receiver {
            let pop = self.at_list_pop()? != 0;
            let append = self.at_list_append()? != 0;
            let set = self.at_dict_set()? != 0;
            if pop || append || set {
                if self.pending_list_append.is_some() || self.pending_dict_set.is_some() {
                    return Err(Fault::Syntax("型別化實參的巢狀容器修改尚未開放".into()));
                }
                if pop {
                    self.list_pop()?;
                } else if append {
                    self.list_append()?;
                    let kind = self.typed_argument_expression(depth + 1)?;
                    self.require_int_operand(&kind)?;
                    self.expect(")")?;
                    self.finish_list_append()?;
                } else {
                    self.dict_set()?;
                    self.dict_set_key()?;
                    self.expect(",")?;
                    let kind = self.typed_argument_expression(depth + 1)?;
                    self.require_int_operand(&kind)?;
                    self.expect(")")?;
                    self.finish_dict_set()?;
                }
                return Ok(FactoryArgumentKind::Int);
            }
        }
        match self.token().clone() {
                TokenKind::Integer(_) => {
                    self.literal()?;
                    Ok(FactoryArgumentKind::Int)
                }
                TokenKind::StringLiteral(value) => {
                    self.cursor += 1;
                    self.emit(&format!("String::from({value:?})"))?;
                    Ok(FactoryArgumentKind::Str)
                }
                TokenKind::Name(_) if self.factory_head_at(self.cursor) => {
                    // 巢狀結果保留完整限定名稱，待正式簽章建立後解析型別。
                    let source = self.take_factory_name()?;
                    self.typed_factory_call(&source, None)?;
                    Ok(FactoryArgumentKind::Call(source))
                }
                TokenKind::Name(source) => {
                    let explicit_move = self.tokens.get(self.cursor + 1)
                        .is_some_and(|t| t.kind == TokenKind::Symbol('.'))
                        && self.tokens.get(self.cursor + 2)
                            .is_some_and(|t| matches!(&t.kind,
                                TokenKind::Name(n) | TokenKind::Keyword(n) if n == "move"))
                        && self.tokens.get(self.cursor + 3)
                            .is_some_and(|t| t.kind == TokenKind::Symbol('('))
                        && self.tokens.get(self.cursor + 4)
                            .is_some_and(|t| t.kind == TokenKind::Symbol(')'));
                    if explicit_move {
                        if self.explicit_move_is_blocked(&source) {
                            return Err(Fault::Syntax(
                                "str 返回函式實參移交暫不允許跨控制流程或有效借用".into()));
                        }
                        let moved_kind = match self.locals.get(&source).map(String::as_str) {
                            Some("owned:str") => "moved:str",
                            Some("const-owned:str") => "moved:const:str",
                            _ => return Err(Fault::Syntax(
                                format!("{source} 不是可移交的 str 實參"))),
                        };
                        self.cursor += 1;
                        self.expect(".")?;
                        self.expect("move")?;
                        self.expect("(")?;
                        self.expect(")")?;
                        self.locals.insert(source.clone(), moved_kind.into());
                        self.emit(&format!("v_{source}"))?;
                        Ok(FactoryArgumentKind::Str)
                    } else {
                        let local_kind = self.locals.get(&source).map(String::as_str);
                        if matches!(local_kind, Some("owned:str" | "const-owned:str")) {
                            if self.source_is_borrowed(&source) {
                                return Err(Fault::Syntax(format!(
                                    "{source} 仍有有效借用，不能直接作函式實參")));
                            }
                            self.cursor += 1;
                            self.emit(&format!("&v_{source}"))?;
                            self.record_argument_loan(&source)?;
                            Ok(FactoryArgumentKind::StrBorrow)
                        } else if matches!(local_kind, Some("borrowed:param:str"))
                            || local_kind.is_some_and(|kind| kind.starts_with("borrowed:const:str:")) {
                            self.cursor += 1;
                            self.emit(&format!("v_{source}"))?;
                            self.record_argument_loan(&source)?;
                            Ok(FactoryArgumentKind::StrBorrow)
                        } else if local_kind.is_some_and(|kind| kind.starts_with("borrowed:var:str:")) {
                            self.cursor += 1;
                            self.emit(&format!("&*v_{source}"))?;
                            self.record_argument_loan(&source)?;
                            Ok(FactoryArgumentKind::StrBorrow)
                        } else {
                            self.value()?;
                            Ok(FactoryArgumentKind::Int)
                        }
                    }
                }
                _ => Err(Fault::Syntax(
                    "型別化實參需要 int 運算式、字串常值或明確 move".into())),
            }
    }
    fn typed_factory_call_inner(&mut self, function: &str, return_kind: Option<&str>) -> R {
        // 先依詞彙序逐項求值，保留 move 來源失效；完成全文後才核對
        // 前向函式的參數型別及返回型別。
        self.expect("(")?;
        // 依序將所有實參先執行為區塊暫存，再借用 &mut Machine 呼叫外層。
        // 避免 v_outer(s, depth+1, v_inner(s,...)) 的 Rust E0499 衝突。
        self.emit("{\n")?;
        let mut kinds: Vec<FactoryArgumentKind> = Vec::new();
        let mut labels = Vec::new();
        while self.matched_width(")") == 0 {
            if !kinds.is_empty() {
                self.expect(",")?;
                if self.matched_width(")") != 0 && labels.first().is_some_and(Option::is_some) {
                    break;
                }
            }
            if kinds.len() >= 64 {
                return Err(Fault::Syntax("str 返回函式實參過多".into()));
            }
            let label = if self.named_argument_at(self.cursor) {
                let label = self.take_name()?;
                self.expect("=")?;
                Some(label)
            } else { None };
            if labels.first().is_some_and(|first: &Option<String>| first.is_some() != label.is_some()) {
                return Err(Fault::Syntax("位置實參與具名實參不得混用".into()));
            }
            labels.push(label);
            let slot = format!("__voiles_str_arg_{}_{}", self.str_factory_depth, kinds.len());
            self.emit(&format!("let {slot} = "))?;
            kinds.push(self.typed_argument_expression(0)?);
            self.emit(";\n")?;
            if self.matched_width(")") == 0 && self.matched_width(",") == 0 {
                return Err(Fault::Syntax("str 返回函式實參缺少逗號或右括號".into()));
            }
        }
        self.expect(")")?;
        if let Some((module, member)) = function.split_once('.') {
            self.emit(&format!("v_{module}_{member}"))?;
        } else {
            self.emit_name(function)?;
        }
        self.emit("(s, depth + 1")?;
        // 位置與具名實參都延後至全文簽章完成後插入；唯讀 str
        // 形參需要在同一位置補上借用，不能讓前向呼叫猜測 ABI。
        let named_insert = Some((self.output.len(), self.str_factory_depth));
        self.str_factory_calls.push(FactoryCall {
            name: function.to_owned(), kinds, labels,
            return_kind: return_kind.map(str::to_owned), named_insert,
        });
        self.emit(")?\n}")
    }
    fn str_local(&mut self) -> R {
        let mutable = self.matched_width("var") != 0;
        self.expect(if mutable { "var" } else { "const" })?;
        let name = self.take_name()?;
        let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
            .is_some_and(|parameters| parameters.contains(&name));
        if parameter || self.locals.contains_key(&name) {
            return Err(Fault::Syntax(format!("重複區域名稱 {name}")));
        }
        self.expect(":")?;
        self.expect("str")?;
        self.expect("=")?;
        match self.token() {
            TokenKind::StringLiteral(value) => {
                let value = value.clone();
                self.cursor += 1;
                if mutable {
                    self.locals.insert(name.clone(), "owned:str".into());
                    self.emit(&format!("let mut v_{name}: String = String::from({value:?});\n"))
                } else {
                    self.locals.insert(name.clone(), "const-owned:str".into());
                    self.emit(&format!("let v_{name}: String = String::from({value:?});\n"))
                }
            }
            TokenKind::Name(source) => {
                let source = source.clone();
                let borrowed = self.tokens.get(self.cursor + 1)
                    .is_some_and(|t| t.kind == TokenKind::Symbol('.'))
                    && self.tokens.get(self.cursor + 2).is_some_and(|t|
                        matches!(&t.kind, TokenKind::Name(n) | TokenKind::Keyword(n)
                            if n == "borrow"))
                    && self.tokens.get(self.cursor + 3)
                        .is_some_and(|t| t.kind == TokenKind::Symbol('('))
                    && self.tokens.get(self.cursor + 4)
                        .is_some_and(|t| t.kind == TokenKind::Symbol(')'));
                if borrowed {
                    self.cursor += 1;
                    self.expect(".")?;
                    self.expect("borrow")?;
                    self.expect("(")?;
                    self.expect(")")?;
                    self.record_alias_uses(&name);
                    if mutable {
                        if self.locals.get(&source).map(String::as_str) != Some("owned:str")
                            || self.source_is_borrowed(&source) {
                            return Err(Fault::Syntax(
                                "獨占 str 借用需要未被借用的 var 擁有者與 var 別名".into()));
                        }
                        self.locals.insert(name.clone(), format!("borrowed:var:str:{source}"));
                        return self.emit(&format!(
                            "let v_{name}: &mut str = v_{source}.as_mut_str();\n"));
                    }
                    let parameter_borrow = self.locals.get(&source).map(String::as_str)
                        == Some("borrowed:param:str");
                    if !matches!(self.locals.get(&source).map(String::as_str),
                        Some("owned:str" | "const-owned:str" | "borrowed:param:str"))
                        || self.source_is_exclusively_borrowed(&source) {
                        return Err(Fault::Syntax(
                            "共享 str 借用需要未被獨占借用的 str 擁有者與 const 別名".into()));
                    }
                    self.locals.insert(name.clone(), format!("borrowed:const:str:{source}"));
                    if parameter_borrow {
                        return self.emit(&format!("let v_{name}: &str = v_{source};\n"));
                    }
                    return self.emit(&format!("let v_{name}: &str = v_{source}.as_str();\n"));
                }
                if self.factory_head_at(self.cursor) {
                    let function = self.take_factory_name()?;
                    let modifier = if mutable { "mut " } else { "" };
                    self.emit(&format!("let {modifier}v_{name}: String = "))?;
                    self.str_factory_call(&function)?;
                    self.locals.insert(name.clone(), if mutable {
                        "owned:str".into()
                    } else {
                        "const-owned:str".into()
                    });
                    return self.emit(";\n");
                }
                if !matches!(self.locals.get(&source).map(String::as_str), Some("owned:str" | "const-owned:str")) {
                    return Err(Fault::Syntax(format!("{source} 不是可移交的擁有字串")));
                }
                // if／match 內的明確移交由合流器要求各臂重建；其餘邊界保守拒絕。
                if self.explicit_move_is_blocked(&source) {
                    return Err(Fault::Syntax("字串移交暫不允許跨控制流程或有效借用".into()));
                }
                self.cursor += 1;
                self.expect(".")?;
                self.expect("move")?;
                self.expect("(")?;
                self.expect(")")?;
                let moved_kind = if self.locals.get(&source).map(String::as_str) == Some("const-owned:str") {
                    "moved:const:str"
                } else {
                    "moved:str"
                };
                self.locals.insert(source.clone(), moved_kind.into());
                if mutable {
                    self.locals.insert(name.clone(), "owned:str".into());
                    self.emit(&format!("let mut v_{name}: String = v_{source};\n"))
                } else {
                    self.locals.insert(name.clone(), "const-owned:str".into());
                    self.emit(&format!("let v_{name}: String = v_{source};\n"))
                }
            }
            _ => Err(Fault::Syntax("str 初始化需要字串常值或明確 move".into())),
        }
    }
    fn match_start(&mut self) -> R {
        // 同一 match 的各 case 共用外層名稱，但不共用分支內宣告。
        self.pending_matches.push((None, BTreeSet::new(), false, 0,
            self.locals.clone(), Vec::new()));
        self.emit("match ")
    }
    fn match_integer_subject(&mut self) -> R {
        let Some((kind, _, _, _, _, _)) = self.pending_matches.last_mut() else {
            return Err(Fault::Syntax("match 邊界無效".into()));
        };
        *kind = Some(MatchKind::Integer);
        Ok(0)
    }
    fn match_boolean_subject(&mut self) -> R {
        let value = if self.matched_width("true") != 0 { "true" }
            else if self.matched_width("false") != 0 { "false" }
            else { return Err(Fault::Syntax("match 需要布林常值".into())); };
        let Some((kind, _, _, _, _, _)) = self.pending_matches.last_mut() else {
            return Err(Fault::Syntax("match 邊界無效".into()));
        };
        *kind = Some(MatchKind::Boolean);
        self.cursor += 1;
        self.emit(value)
    }
    fn match_pattern(&mut self) -> R {
        let Some(kind) = self.pending_matches.last().and_then(|(kind, _, _, _, _, _)| *kind) else {
            return Err(Fault::Syntax("match 邊界無效".into()));
        };
        let (value, emitted) = match kind {
            MatchKind::Integer => {
                let (negative, raw) = if self.matched_width("-") != 0 {
                    self.cursor += 1;
                    let TokenKind::Integer(raw) = self.token() else {
                        return Err(Fault::Syntax("case 需要整數常值".into()));
                    };
                    (true, raw.clone())
                } else {
                    let TokenKind::Integer(raw) = self.token() else {
                        return Err(Fault::Syntax("case 需要整數常值".into()));
                    };
                    (false, raw.clone())
                };
                let value = if negative {
                    crate::syntax_shared::negative_integer_i64(&raw)
                } else {
                    crate::syntax_shared::integer_i64(&raw)
                }.map_err(|_| Fault::Syntax("case 整數常值無效".into()))?;
                (value, format!("{value}i64"))
            }
            MatchKind::Boolean => {
                let value = if self.matched_width("true") != 0 { 1 }
                    else if self.matched_width("false") != 0 { 0 }
                    else { return Err(Fault::Syntax("case 需要布林常值".into())); };
                (value, if value == 1 { "true".into() } else { "false".into() })
            }
        };
        self.cursor += 1;
        let Some((_, seen, wildcard, _, _, _)) = self.pending_matches.last_mut() else {
            return Err(Fault::Syntax("match 邊界無效".into()));
        };
        if *wildcard { return Err(Fault::Syntax("預設分支只能位於末尾".into())); }
        if !seen.insert(value) { return Err(Fault::Syntax("case 常值重複".into())); }
        self.emit(&format!("{emitted} => {{\n"))
    }
    fn match_wildcard(&mut self) -> R {
        self.expect("_")?;
        let Some((kind, seen, wildcard, _, _, _)) = self.pending_matches.last_mut() else {
            return Err(Fault::Syntax("match 邊界無效".into()));
        };
        if *wildcard { return Err(Fault::Syntax("預設分支重複".into())); }
        if *kind == Some(MatchKind::Boolean) && seen.len() == 2 {
            return Err(Fault::Syntax("所有布林值都已有分支".into()));
        }
        *wildcard = true;
        self.emit("_ => {\n")
    }
    fn finish_match_arm(&mut self) -> R {
        let Some((_, _, _, arms, outer_locals, completed_arms)) = self.pending_matches.last_mut() else {
            return Err(Fault::Syntax("match 邊界無效".into()));
        };
        *arms += 1;
        completed_arms.push(self.locals.clone());
        // 真 Rust 的 case 區塊結束後區域名稱亦到期。
        self.locals = outer_locals.clone();
        self.emit("},\n")
    }
    fn finish_match(&mut self) -> R {
        let (kind, seen, wildcard, arms, outer_locals, mut completed_arms) = self.pending_matches.pop()
            .ok_or_else(|| Fault::Syntax("match 邊界無效".into()))?;
        if kind.is_none() { return Err(Fault::Syntax("match 缺少比對值".into())); }
        if arms == 0 { return Err(Fault::Syntax("match 需要至少一個 case".into())); }
        let exhaustive_boolean = kind == Some(MatchKind::Boolean) && seen.len() == 2;
        if !wildcard && !exhaustive_boolean {
            // 非窮盡 match 仍有未命中且直接落到後續語句的可達路徑。
            completed_arms.push(outer_locals.clone());
            self.emit("_ => {},\n")?;
        }
        let mut merged = outer_locals.clone();
        for name in outer_locals.keys() {
            let Some(first) = completed_arms.first().and_then(|locals| locals.get(name)) else {
                return Err(Fault::Syntax(format!("match 分支遺失外層變數 {name}")));
            };
            let outer = outer_locals.get(name).map(String::as_str);
            if matches!(outer, Some("owned:str" | "const-owned:str"))
                && matches!(first.as_str(), "moved:str" | "moved:const:str") {
                return Err(Fault::Syntax(format!(
                    "match 各分支的 {name} 移交後必須在合流前重新初始化")));
            }
            if completed_arms.iter().any(|locals| locals.get(name) != Some(first)) {
                return Err(Fault::Syntax(format!("match 分支的 {name} 資源狀態無法安全合流")));
            }
            merged.insert(name.clone(), first.clone());
        }
        self.locals = merged;
        self.emit("}\n")
    }
    fn local(&mut self) -> R {
        let name = self.take_name()?;
        let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
            .is_some_and(|parameters| parameters.contains(&name));
        if parameter || self.locals.contains_key(&name) { return Err(Fault::Syntax(format!("重複區域名稱 {name}"))); }
        self.pending_local = Some((name.clone(), String::new()));
        self.emit(&format!("let mut v_{name}"))
    }
    fn local_type(&mut self) -> R {
        let kind = self.take_name()?;
        if !self.structures.contains_key(&kind) { return Err(Fault::Syntax(format!("未知結構 {kind}"))); }
        let name = {
            let Some((name, pending)) = self.pending_local.as_mut() else { return Err(Fault::Syntax("區域型別邊界無效".into())); };
            *pending = kind.clone();
            name.clone()
        };
        self.locals.insert(name, format!("struct:{kind}"));
        let ident = self.struct_ident(&kind);
        self.emit(&format!(": {ident}"))
    }
    fn constructor(&mut self) -> R {
        let kind = self.take_name()?;
        let Some((_, expected)) = self.pending_local.take() else { return Err(Fault::Syntax("建立式邊界無效".into())); };
        if kind != expected { return Err(Fault::Syntax(format!("建立式型別應為 {expected}"))); }
        self.pending_constructor = Some(kind.clone());
        self.constructor_fields.clear();
        let ident = self.struct_ident(&kind);
        self.emit(&format!(" = {ident}{{"))
    }
    fn constructor_field(&mut self) -> R {
        let field = self.take_name()?;
        let kind = self.pending_constructor.as_ref().ok_or_else(|| Fault::Syntax("具名欄位不在建立式中".into()))?;
        if !self.structures.get(kind).expect("建立式結構已驗證").iter().any(|(name, _)| name == &field) {
            return Err(Fault::Syntax(format!("未知欄位 {field}")));
        }
        if !self.constructor_fields.insert(field.clone()) { return Err(Fault::Syntax(format!("重複建立欄位 {field}"))); }
        let comma = if self.constructor_fields.len() > 1 { "," } else { "" };
        self.emit(&format!("{comma}f_{field}:"))
    }
    fn finish_constructor(&mut self) -> R {
        let kind = self.pending_constructor.take().ok_or_else(|| Fault::Syntax("建立式邊界無效".into()))?;
        let omitted: Vec<_> = self.structures.get(&kind).expect("建立式結構已驗證").iter()
            .filter(|(name, _)| !self.constructor_fields.contains(name)).cloned().collect();
        for (name, value) in omitted {
            let comma = if self.constructor_fields.is_empty() { "" } else { "," };
            self.emit(&format!("{comma}f_{name}:{value}i64"))?;
            self.constructor_fields.insert(name);
        }
        self.constructor_fields.clear();
        self.emit("}")
    }
    fn field_value(&mut self) -> R {
        let local = self.take_name()?;
        self.expect(".")?;
        let field = self.take_name()?;
        let kind = self.locals.get(&local).and_then(|kind| kind.strip_prefix("struct:"))
            .ok_or_else(|| Fault::Syntax(format!("{local} 不是結構")))?;
        if !self.structures.get(kind).expect("區域結構已驗證").iter().any(|(name, _)| name == &field) {
            return Err(Fault::Syntax(format!("未知欄位 {field}")));
        }
        self.emit(&format!("v_{local}.f_{field}"))
    }
    fn field_target(&mut self) -> R {
        let local = self.take_name()?;
        self.expect(".")?;
        let field = self.take_name()?;
        let kind = self.locals.get(&local).and_then(|kind| kind.strip_prefix("struct:"))
            .ok_or_else(|| Fault::Syntax(format!("{local} 不是結構")))?;
        if !self.structures.get(kind).expect("區域結構已驗證").iter().any(|(name, _)| name == &field) {
            return Err(Fault::Syntax(format!("未知欄位 {field}")));
        }
        self.emit(&format!("v_{local}.f_{field} = "))
    }
    fn list_local(&mut self) -> R {
        let name = self.take_name()?;
        let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
            .is_some_and(|parameters| parameters.contains(&name));
        if parameter || self.locals.contains_key(&name) { return Err(Fault::Syntax(format!("重複區域名稱 {name}"))); }
        self.locals.insert(name.clone(), "list:int".into());
        self.list_items = 0;
        self.emit(&format!("let mut v_{name}: Vec<i64> = vec!["))
    }
    fn list_item(&mut self) -> R {
        if self.list_items != 0 { self.emit(",")?; }
        self.list_items += 1;
        Ok(0)
    }
    fn finish_list(&mut self) -> R {
        self.list_items = 0;
        self.emit("]")
    }
    fn nested_list_local(&mut self) -> R {
        let name = self.take_name()?;
        let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
            .is_some_and(|parameters| parameters.contains(&name));
        if parameter || self.locals.contains_key(&name) {
            return Err(Fault::Syntax(format!("重複區域名稱 {name}")));
        }
        self.locals.insert(name.clone(), "list:list:int".into());
        self.nested_rows = 0;
        self.nested_items = 0;
        self.emit(&format!("let v_{name}: Vec<Vec<i64>> = vec!["))
    }
    fn nested_row(&mut self) -> R {
        if self.nested_rows != 0 { self.emit(",")?; }
        self.nested_rows += 1;
        self.nested_items = 0;
        self.emit("vec![")
    }
    fn nested_item(&mut self) -> R {
        if self.nested_items != 0 { self.emit(",")?; }
        self.nested_items += 1;
        Ok(0)
    }
    fn finish_nested_row(&mut self) -> R {
        self.nested_items = 0;
        self.emit("]")
    }
    fn finish_nested_list(&mut self) -> R {
        self.nested_rows = 0;
        self.nested_items = 0;
        self.emit("]")
    }
    fn dict_local(&mut self) -> R {
        let name = self.take_name()?;
        let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
            .is_some_and(|parameters| parameters.contains(&name));
        if parameter || self.locals.contains_key(&name) {
            return Err(Fault::Syntax(format!("重複區域名稱 {name}")));
        }
        self.locals.insert(name.clone(), "dict:str:int".into());
        self.dict_items = 0;
        self.dict_keys.clear();
        self.emit(&format!("let mut v_{name}: Vec<(&'static str, i64)> = vec!["))
    }
    fn dict_key(&mut self) -> R {
        let TokenKind::StringLiteral(key) = self.token() else {
            return Err(Fault::Syntax("dict{str,int} 的鍵必須是 str 常值".into()));
        };
        let key = key.clone();
        if !self.dict_keys.insert(key.clone()) {
            return Err(Fault::Syntax(format!("字典常值的鍵重複：{key}")));
        }
        self.cursor += 1;
        self.expect(":")?;
        let comma = if self.dict_items == 0 { "" } else { "," };
        self.dict_items += 1;
        self.emit(&format!("{comma}({key:?},"))
    }
    fn finish_dict(&mut self) -> R {
        self.dict_items = 0;
        self.dict_keys.clear();
        self.emit("]")
    }
    fn nested_dict_local(&mut self) -> R {
        let name = self.take_name()?;
        let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
            .is_some_and(|parameters| parameters.contains(&name));
        if parameter || self.locals.contains_key(&name) {
            return Err(Fault::Syntax(format!("重複區域名稱 {name}")));
        }
        self.locals.insert(name.clone(), "dict:str:list:int".into());
        self.dict_items = 0;
        self.dict_keys.clear();
        self.nested_items = 0;
        self.emit(&format!("let v_{name}: Vec<(&'static str, Vec<i64>)> = vec!["))
    }
    fn nested_dict_key(&mut self) -> R {
        let TokenKind::StringLiteral(key) = self.token() else {
            return Err(Fault::Syntax("dict{str,list[int]} 的鍵必須是 str 常值".into()));
        };
        let key = key.clone();
        if !self.dict_keys.insert(key.clone()) {
            return Err(Fault::Syntax(format!("字典常值的鍵重複：{key}")));
        }
        self.cursor += 1;
        self.expect(":")?;
        let comma = if self.dict_items == 0 { "" } else { "," };
        self.dict_items += 1;
        self.nested_items = 0;
        self.emit(&format!("{comma}({key:?},vec!["))
    }
    fn finish_nested_dict_value(&mut self) -> R {
        self.nested_items = 0;
        self.emit("])")
    }
    fn finish_nested_dict(&mut self) -> R {
        self.dict_items = 0;
        self.dict_keys.clear();
        self.nested_items = 0;
        self.emit("]")
    }
    fn readable_text(&self, name: &str) -> Result<bool, Fault> {
        let kind = self.locals.get(name).map(String::as_str).unwrap_or("");
        if matches!(kind, "const-owned:str" | "owned:str") && self.source_is_borrowed(name) {
            return Err(Fault::Syntax(format!("{name} 仍被借用，不能直接讀取原持有者")));
        }
        Ok(matches!(kind, "const-owned:str" | "owned:str" | "borrowed:param:str" | "error:str")
            || kind.starts_with("borrowed:const:str:") || kind.starts_with("borrowed:var:str:"))
    }
    fn text_runtime(&mut self) -> String {
        self.uses_text_indices = true;
        format!("__voiles_text_{}", self.module.as_deref().unwrap_or("unit"))
    }
    fn at_text_index(&self) -> bool {
        matches!(self.token(), TokenKind::Name(_)) && self.tokens.get(self.cursor + 1)
            .is_some_and(|token| token.kind == TokenKind::Symbol('['))
    }
    fn text_offset(&mut self) -> R {
        self.expect("[")?;
        if matches!(self.token(), TokenKind::Name(_)) {
            self.integer_name()?;
        } else {
            if self.matched_width("-") != 0 { self.expect("-")?; self.emit("-")?; }
            if self.at_integer()? == 0 { return Err(Fault::Syntax("字串索引需要整數".into())); }
            self.literal()?;
        }
        self.expect("]")
    }
    fn text_byte(&mut self) -> R {
        let name = self.take_name()?;
        if !self.readable_text(&name)? { return Err(Fault::Syntax(format!("{name} 不是可讀字串"))); }
        let runtime = self.text_runtime();
        self.emit(&format!("{runtime}::byte(&v_{name},"))?;
        self.text_offset()?;
        self.emit(",")?;
        self.text_offset()?;
        self.emit(").ok_or(Fault::Overflow)?")
    }
    fn list_len(&mut self) -> R {
        self.expect("len")?;
        self.expect("(")?;
        let name = self.take_name()?;
        self.expect(")")?;
        if self.readable_text(&name)? {
            let runtime = self.text_runtime();
            return self.emit(&format!("{runtime}::len(&v_{name})"));
        }
        if !matches!(self.locals.get(&name).map(String::as_str),
            Some("list:int" | "borrow:list:int" | "list:list:int" | "dict:str:int" | "dict:str:list:int")) {
            return Err(Fault::Syntax(format!("{name} 不是已支援的容器")));
        }
        self.emit(&format!("(v_{name}.len() as i64)"))
    }
    fn list_append(&mut self) -> R {
        let name = self.take_name()?;
        if self.locals.get(&name).map(String::as_str) != Some("list:int") {
            return Err(Fault::Syntax(format!("{name} 不是 list[int]")));
        }
        if self.pending_list_borrows.iter().any(|(owner, _, _)| owner == &name) {
            return Err(Fault::Syntax("有效唯讀元素借用期間不能修改清單".into()));
        }
        self.expect(".")?;
        self.expect("append")?;
        self.expect("(")?;
        self.pending_list_append = Some(name.clone());
        self.emit(&format!("{{ v_{name}.push("))
    }
    fn finish_list_append(&mut self) -> R {
        let name = self.pending_list_append.take()
            .ok_or_else(|| Fault::Syntax("append 邊界無效".into()))?;
        self.emit(&format!("); v_{name}.len() as i64 }}"))
    }
    fn list_pop(&mut self) -> R {
        let name = self.take_name()?;
        if self.locals.get(&name).map(String::as_str) != Some("list:int") {
            return Err(Fault::Syntax(format!("{name} 不是 list[int]")));
        }
        if self.pending_list_borrows.iter().any(|(owner, _, _)| owner == &name) {
            return Err(Fault::Syntax("有效唯讀元素借用期間不能修改清單".into()));
        }
        self.expect(".")?;
        self.expect("pop")?;
        self.expect("(")?;
        self.expect(")")?;
        self.emit(&format!("v_{name}.pop().ok_or_else(|| Fault::Syntax(\"清單為空\".into()))?"))
    }
    fn dict_set(&mut self) -> R {
        let name = self.take_name()?;
        if self.locals.get(&name).map(String::as_str) != Some("dict:str:int") {
            return Err(Fault::Syntax(format!("{name} 不是 dict{{str,int}}")));
        }
        if self.pending_dict_borrow.as_ref().is_some_and(|(owner, _, _)| owner == &name) {
            return Err(Fault::Syntax("有效唯讀元素借用期間不能修改字典".into()));
        }
        if self.pending_dict_set.is_some() {
            return Err(Fault::Syntax("巢狀字典 set 尚未開放".into()));
        }
        self.expect(".")?;
        self.expect("set")?;
        self.expect("(")?;
        self.pending_dict_set = Some((name, None));
        Ok(0)
    }
    fn dict_set_key(&mut self) -> R {
        let TokenKind::StringLiteral(key) = self.token() else {
            return Err(Fault::Syntax("dict{str,int}.set 的鍵必須是 str 常值".into()));
        };
        let key = key.clone();
        self.cursor += 1;
        let Some((_, pending_key)) = self.pending_dict_set.as_mut() else {
            return Err(Fault::Syntax("字典 set 邊界無效".into()));
        };
        *pending_key = Some(key);
        self.emit("{ let v_dict_value = ")
    }
    fn finish_dict_set(&mut self) -> R {
        let (owner, key) = self.pending_dict_set.take()
            .ok_or_else(|| Fault::Syntax("字典 set 邊界無效".into()))?;
        let key = key.ok_or_else(|| Fault::Syntax("字典 set 缺少鍵".into()))?;
        self.emit(&format!("; if let Some((_, current)) = v_{owner}.iter_mut().find(|(k, _)| *k == {key:?}) {{ *current = v_dict_value; }} else {{ v_{owner}.push(({key:?}, v_dict_value)); }} v_{owner}.len() as i64 }}"))
    }
    fn return_start(&mut self) -> R {
        if !self.pending_list_borrows.is_empty() || self.pending_dict_borrow.is_some()
            || !self.pending_matches.is_empty() || !self.pending_tries.is_empty() {
            self.emit("return Ok(")
        } else {
            self.emit("Ok(")
        }
    }
    fn list_owner(&mut self) -> R {
        let name = self.take_name()?;
        if !matches!(self.locals.get(&name).map(String::as_str),
            Some("list:int" | "borrow:list:int" | "list:list:int")) {
            return Err(Fault::Syntax(format!("{name} 不是可選取的清單")));
        }
        if self.pending_dict_borrow.is_some()
            && self.locals.get(&name).map(String::as_str) != Some("borrow:list:int") {
            return Err(Fault::Syntax("清單借用邊界無效".into()));
        }
        let outer_locals = self.locals.clone();
        self.pending_list_borrows.push((name.clone(), None, outer_locals));
        self.emit("match usize::try_from(")
    }
    fn list_alias(&mut self) -> R {
        let alias = self.take_name()?;
        let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
            .is_some_and(|parameters| parameters.contains(&alias));
        if parameter || self.locals.contains_key(&alias) {
            return Err(Fault::Syntax(format!("重複區域名稱 {alias}")));
        }
        let (owner, element_kind) = {
            let Some((owner, pending_alias, _)) = self.pending_list_borrows.last_mut() else {
                return Err(Fault::Syntax("清單借用邊界無效".into()));
            };
            *pending_alias = Some(alias.clone());
            let element_kind = if self.locals.get(owner).map(String::as_str) == Some("list:list:int") {
                "borrow:list:int"
            } else {
                "int"
            };
            (owner.clone(), element_kind)
        };
        self.locals.insert(alias.clone(), element_kind.into());
        let binding = if element_kind == "int" {
            format!("let v_{alias}: i64 = *v_{alias};\n")
        } else {
            format!("let v_{alias}: &Vec<i64> = v_{alias};\n")
        };
        self.emit(&format!(").ok().and_then(|i| v_{owner}.get(i)) {{\nSome(v_{alias}) => {{\n{binding}"))
    }
    fn finish_list_borrow(&mut self) -> R {
        let (_, alias, outer_locals) = self.pending_list_borrows.pop()
            .ok_or_else(|| Fault::Syntax("清單借用邊界無效".into()))?;
        let _alias = alias.ok_or_else(|| Fault::Syntax("清單借用缺少元素名稱".into()))?;
        for (name, kind) in &outer_locals {
            if self.locals.get(name) != Some(kind) {
                if matches!(kind.as_str(), "owned:str" | "const-owned:str")
                    && matches!(self.locals.get(name).map(String::as_str),
                        Some("moved:str" | "moved:const:str")) {
                    return Err(Fault::Syntax(format!(
                        "with 區塊的 {name} 移交後必須在離開前重新初始化")));
                }
                return Err(Fault::Syntax(format!("with 外層名稱 {name} 資源狀態無法安全合流")));
            }
        }
        self.locals = outer_locals;
        self.emit("}\nNone => return Err(Fault::Syntax(\"清單索引越界\".into()))\n};\n")
    }
    fn dict_owner(&mut self) -> R {
        let name = self.take_name()?;
        if !matches!(self.locals.get(&name).map(String::as_str),
            Some("dict:str:int" | "dict:str:list:int")) {
            return Err(Fault::Syntax(format!("{name} 不是可選取的字典")));
        }
        if self.pending_dict_borrow.is_some() || !self.pending_list_borrows.is_empty() {
            return Err(Fault::Syntax("字典借用邊界無效".into()));
        }
        let outer_locals = self.locals.clone();
        self.pending_dict_borrow = Some((name.clone(), None, outer_locals));
        self.emit(&format!("match v_{name}.iter().find(|(k, _)| *k == "))
    }
    fn dict_selector(&mut self) -> R {
        let TokenKind::StringLiteral(key) = self.token() else {
            return Err(Fault::Syntax("dict{str,int} 查找鍵必須是 str 常值".into()));
        };
        let key = key.clone();
        self.cursor += 1;
        self.emit(&format!("{key:?}"))
    }
    fn dict_alias(&mut self) -> R {
        let alias = self.take_name()?;
        let parameter = self.current_function.as_ref().and_then(|f| self.functions.get(f))
            .is_some_and(|parameters| parameters.contains(&alias));
        if parameter || self.locals.contains_key(&alias) {
            return Err(Fault::Syntax(format!("重複區域名稱 {alias}")));
        }
        let element_kind = {
            let Some((owner, pending_alias, _)) = self.pending_dict_borrow.as_mut() else {
                return Err(Fault::Syntax("字典借用邊界無效".into()));
            };
            *pending_alias = Some(alias.clone());
            if self.locals.get(owner).map(String::as_str) == Some("dict:str:list:int") {
                "borrow:list:int"
            } else {
                "int"
            }
        };
        self.locals.insert(alias.clone(), element_kind.into());
        let binding = if element_kind == "int" {
            format!("let v_{alias}: i64 = *v_{alias};\n")
        } else {
            format!("let v_{alias}: &Vec<i64> = v_{alias};\n")
        };
        self.emit(&format!(").map(|(_, value)| value) {{\nSome(v_{alias}) => {{\n{binding}"))
    }
    fn finish_dict_borrow(&mut self) -> R {
        let (_, alias, outer_locals) = self.pending_dict_borrow.take()
            .ok_or_else(|| Fault::Syntax("字典借用邊界無效".into()))?;
        let _alias = alias.ok_or_else(|| Fault::Syntax("字典借用缺少元素名稱".into()))?;
        for (name, kind) in &outer_locals {
            if self.locals.get(name) != Some(kind) {
                if matches!(kind.as_str(), "owned:str" | "const-owned:str")
                    && matches!(self.locals.get(name).map(String::as_str),
                        Some("moved:str" | "moved:const:str")) {
                    return Err(Fault::Syntax(format!(
                        "with 區塊的 {name} 移交後必須在離開前重新初始化")));
                }
                return Err(Fault::Syntax(format!("with 外層名稱 {name} 資源狀態無法安全合流")));
            }
        }
        self.locals = outer_locals;
        self.emit("}\nNone => return Err(Fault::Syntax(\"字典查找缺少鍵\".into()))\n};\n")
    }
    fn call(&mut self) -> R {
        let name = self.take_name()?;
        let index = self.calls.len();
        self.call_stack.push(index);
        self.argument_loans.push(BTreeSet::new());
        if let Some((module, member)) = self.imported_functions.get(&name) {
            self.calls.push((Some(module.clone()), member.clone(), 0, Vec::new()));
            self.emit(&format!("v_{module}_{member}"))
        } else {
            self.calls.push((None, name.clone(), 0, Vec::new()));
            self.emit_name(&name)
        }
    }
    fn module_call(&mut self) -> R {
        let module = self.take_name()?;
        if !self.imports.contains(&module) { return Err(Fault::Syntax(format!("未匯入模組 {module}"))); }
        self.expect(".")?;
        let name = self.take_name()?;
        let index = self.calls.len();
        self.calls.push((Some(module.clone()), name.clone(), 0, Vec::new()));
        self.call_stack.push(index);
        self.argument_loans.push(BTreeSet::new());
        self.emit(&format!("v_{module}_{name}"))
    }
    fn argument(&mut self) -> R {
        let Some(index) = self.call_stack.last().copied() else {
            return Err(Fault::Syntax("實參不在呼叫中".into()));
        };
        self.calls[index].2 += 1;
        self.calls[index].3.push("int".into());
        self.call_argument_uses.insert((index, self.calls[index].2 - 1), CallArgumentUse::Int);
        Ok(0)
    }
    fn at_str_borrow_argument(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Name(name)
                if matches!(self.locals.get(name).map(String::as_str),
                    Some("owned:str" | "const-owned:str")))
            && self.tokens.get(self.cursor + 1).is_some_and(|token|
                matches!(token.kind, TokenKind::Symbol(',') | TokenKind::Symbol(')')))))
    }
    fn record_argument_loan(&mut self, name: &str) -> R {
        let kind = self.locals.get(name).map(String::as_str).unwrap_or("");
        let owner = kind.strip_prefix("borrowed:const:str:")
            .or_else(|| kind.strip_prefix("borrowed:var:str:")).unwrap_or(name);
        self.argument_loans.last_mut().ok_or_else(|| Fault::Syntax("實參缺少呼叫範圍".into()))?
            .insert(owner.to_owned());
        Ok(0)
    }
    fn str_borrow_argument(&mut self) -> R {
        let index = self.call_stack.last().copied()
            .ok_or_else(|| Fault::Syntax("字串借用實參不在呼叫中".into()))?;
        let name = self.take_name()?;
        if self.source_is_borrowed(&name) {
            return Err(Fault::Syntax(format!("{name} 仍有有效借用，不能直接作函式實參")));
        }
        self.record_argument_loan(&name)?;
        let start = self.output.len() + 2;
        self.emit(&format!(", v_{name}"))?;
        let end = self.output.len();
        self.calls[index].2 += 1;
        self.calls[index].3.push("str".into());
        self.call_argument_uses.insert((index, self.calls[index].2 - 1),
            CallArgumentUse::StrBorrow { start, end });
        Ok(0)
    }
    fn at_str_literal_argument(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::StringLiteral(_))))
    }
    fn str_literal_argument(&mut self) -> R {
        let index = self.call_stack.last().copied()
            .ok_or_else(|| Fault::Syntax("字串實參不在呼叫中".into()))?;
        // A literal creates a fresh owned String, including across modules.
        // Named owners use the separate ownership-state transition.
        let TokenKind::StringLiteral(value) = self.token() else {
            return Err(Fault::Syntax("預期字串常值實參".into()));
        };
        let value = value.clone();
        self.cursor += 1;
        let start = self.output.len() + 2;
        self.emit(&format!(", String::from({value:?})"))?;
        let end = self.output.len();
        self.calls[index].2 += 1;
        self.calls[index].3.push("str".into());
        self.call_argument_uses.insert((index, self.calls[index].2 - 1),
            CallArgumentUse::StrLiteral { start, end });
        Ok(0)
    }
    fn at_str_move_argument(&self) -> R {
        Ok(i64::from(matches!(self.token(), TokenKind::Name(name)
                if matches!(self.locals.get(name).map(String::as_str), Some("owned:str" | "const-owned:str")))
            && self.tokens.get(self.cursor + 1).is_some_and(|t| t.kind == TokenKind::Symbol('.'))
            && self.tokens.get(self.cursor + 2).is_some_and(|t|
                matches!(&t.kind, TokenKind::Name(k) | TokenKind::Keyword(k) if k == "move"))
            && self.tokens.get(self.cursor + 3).is_some_and(|t| t.kind == TokenKind::Symbol('('))
            && self.tokens.get(self.cursor + 4).is_some_and(|t| t.kind == TokenKind::Symbol(')'))))
    }
    fn str_move_argument(&mut self) -> R {
        let index = self.call_stack.last().copied()
            .ok_or_else(|| Fault::Syntax("字串實參不在呼叫中".into()))?;
        // Qualified calls share the same move state and control-flow guards.
        // finish_names verifies the imported signature before returning output.
        let name = self.take_name()?;
        if self.explicit_move_is_blocked(&name) {
            return Err(Fault::Syntax("字串實參移交暫不允許跨控制流程或有效借用".into()));
        }
        let kind = self.locals.get(&name).map(String::as_str).ok_or_else(||
            Fault::Syntax(format!("未知字串擁有者 {name}")))?;
        let moved_kind = match kind {
            "owned:str" => "moved:str",
            "const-owned:str" => "moved:const:str",
            _ => return Err(Fault::Syntax(format!("{name} 不是可移交的擁有字串"))),
        };
        self.expect(".")?;
        self.expect("move")?;
        self.expect("(")?;
        self.expect(")")?;
        self.locals.insert(name.clone(), moved_kind.into());
        let start = self.output.len() + 2;
        self.emit(&format!(", v_{name}"))?;
        let end = self.output.len();
        self.calls[index].2 += 1;
        self.calls[index].3.push("str".into());
        self.call_argument_uses.insert((index, self.calls[index].2 - 1),
            CallArgumentUse::StrMove { start, end });
        Ok(0)
    }
    fn finish_call(&mut self) -> R {
        self.argument_loans.pop();
        self.call_stack.pop().ok_or_else(|| Fault::Syntax("呼叫邊界無效".into()))?;
        Ok(0)
    }
    fn factory_signature(&self, name: &str) -> Result<(&Vec<String>, &Vec<String>, &String), Fault> {
        if let Some((module, member)) = name.split_once('.') {
                let signature = self.external_functions.get(&(module.to_owned(), member.to_owned()))
                    .ok_or_else(|| Fault::Syntax(format!("未知模組函式 {name}")))?;
                Ok((&signature.param_names, &signature.param_kinds, &signature.return_kind))
            } else {
                let expected_kinds = self.function_param_kinds.get(name)
                    .ok_or_else(|| Fault::Syntax(format!("未知巢狀函式 {name}")))?;
                let declared_return = self.function_return_kinds.get(name)
                    .ok_or_else(|| Fault::Syntax(format!("未知巢狀函式返回型別 {name}")))?;
                let param_names = self.functions.get(name)
                    .ok_or_else(|| Fault::Syntax(format!("未知函式參數名稱 {name}")))?;
                Ok((param_names, expected_kinds, declared_return))
            }
    }
    fn factory_modes(&self, name: &str) -> Result<&Vec<String>, Fault> {
        if let Some((module, member)) = name.split_once('.') {
            self.external_functions.get(&(module.to_owned(), member.to_owned()))
                .map(|signature| &signature.param_modes)
                .ok_or_else(|| Fault::Syntax(format!("未知模組函式 {name}")))
        } else {
            self.function_param_modes.get(name)
                .ok_or_else(|| Fault::Syntax(format!("未知函式參數模式 {name}")))
        }
    }
    fn finish_names(&mut self) -> R {
        if self.current_function.is_some() || !self.call_stack.is_empty() {
            return Err(Fault::Syntax("名稱解析邊界無效".into()));
        }
        let mut output_patches: Vec<(usize, String)> = Vec::new();
        for (call_index, (module, name, actual, actual_kinds)) in self.calls.iter().enumerate() {
            let expected = if let Some(module) = module {
                self.external_functions.get(&(module.clone(), name.clone()))
                    .map(|signature| signature.param_kinds.len())
            } else {
                self.functions.get(name).map(Vec::len)
            };
            let Some(expected) = expected else {
                let qualified = module.as_ref().map_or_else(|| name.clone(), |m| format!("{m}.{name}"));
                return Err(Fault::Syntax(format!("未知函式 {qualified}")));
            };
            if *actual != expected {
                return Err(Fault::Syntax(format!("函式 {name} 預期 {expected} 個實參，收到 {actual} 個")));
            }
            if module.is_none() {
                let expected_kinds = self.function_param_kinds.get(name)
                    .ok_or_else(|| Fault::Syntax(format!("未知函式型別 {name}")))?;
                if expected_kinds != actual_kinds {
                    return Err(Fault::Syntax(format!("函式 {name} 的 str／int 實參型別不符")));
                }
                if self.function_return_kinds.get(name).map(String::as_str) != Some("int") {
                    return Err(Fault::Syntax(format!("函式 {name} 不回傳 int")));
                }
            } else {
                let module = module.as_ref().expect("external call has a module");
                let signature = self.external_functions.get(&(module.clone(), name.clone()))
                    .ok_or_else(|| Fault::Syntax(format!("未知模組函式 {module}.{name}")))?;
                if signature.return_kind != "int" {
                    return Err(Fault::Syntax(format!(
                        "跨模組函式 {module}.{name} 不回傳 int")));
                }
                if signature.param_kinds != *actual_kinds {
                    return Err(Fault::Syntax(format!(
                        "跨模組函式 {module}.{name} 的 str／int 實參型別不符")));
                }
             }
            let expected_modes = if let Some(module) = module {
                &self.external_functions.get(&(module.clone(), name.clone()))
                    .expect("跨模組簽章已核對").param_modes
            } else {
                self.function_param_modes.get(name)
                    .ok_or_else(|| Fault::Syntax(format!("未知函式參數模式 {name}")))?
            };
            for (argument_index, mode) in expected_modes.iter().enumerate() {
                let use_kind = self.call_argument_uses.get(&(call_index, argument_index))
                    .ok_or_else(|| Fault::Syntax(format!("函式 {name} 缺少實參所有權證據")))?;
                match (mode.as_str(), use_kind) {
                    ("copy", CallArgumentUse::Int) => {}
                    ("borrow", CallArgumentUse::StrLiteral { start, .. })
                    | ("borrow", CallArgumentUse::StrBorrow { start, .. }) => {
                        output_patches.push((*start, "&".into()));
                    }
                    ("borrow", CallArgumentUse::StrMove { start, end }) => {
                        output_patches.push((*start, "&{".into()));
                        output_patches.push((*end, "}".into()));
                    }
                    ("owned", CallArgumentUse::StrLiteral { .. })
                    | ("owned", CallArgumentUse::StrMove { .. }) => {}
                    ("owned", CallArgumentUse::StrBorrow { .. }) => {
                        return Err(Fault::Syntax(format!(
                            "函式 {name} 的擁有型 str 參數需要明確 move")));
                    }
                    _ => return Err(Fault::Syntax(format!(
                        "函式 {name} 的實參所有權模式不符"))),
                }
            }
        }
        for call in &self.str_factory_calls {
            let name = &call.name;
            let actual_kinds = &call.kinds;
            let return_kind = &call.return_kind;
            let (param_names, expected_kinds, declared_return) = self.factory_signature(name)?;
            if expected_kinds.len() != actual_kinds.len()
                || return_kind.as_ref().is_some_and(|kind| kind != declared_return) {
                return Err(Fault::Syntax(
                    format!("巢狀函式 {name} 的參數數量、型別或返回型別不符")));
            }
            let mut ordered = vec![None; expected_kinds.len()];
            for (source_index, (label, actual)) in call.labels.iter().zip(actual_kinds).enumerate() {
                let slot = match label {
                    Some(label) => param_names.iter().position(|param| param == label)
                        .ok_or_else(|| Fault::Syntax(format!("函式 {name} 未知具名實參 {label}")))?,
                    None => source_index,
                };
                if ordered[slot].replace(source_index).is_some() {
                    return Err(Fault::Syntax(format!("函式 {name} 重複指定實參 {}", param_names[slot])));
                }
                let expected = &expected_kinds[slot];
                let actual_kind = match actual {
                    FactoryArgumentKind::Int => "int",
                    FactoryArgumentKind::Str | FactoryArgumentKind::StrBorrow => "str",
                    FactoryArgumentKind::Call(callee) => self.factory_signature(callee)?.2.as_str(),
                };
                if expected != actual_kind {
                    return Err(Fault::Syntax(format!(
                        "巢狀函式 {name} 的實參型別不符：預期 {expected}，實際 {actual_kind}")));
                }
            }
            if let Some((offset, depth)) = call.named_insert {
                let mut args = String::new();
                let modes = self.factory_modes(name)?;
                for (slot, source_index) in ordered.into_iter().enumerate() {
                    let source_index = source_index.ok_or_else(|| Fault::Syntax(format!("函式 {name} 缺少具名實參")))?;
                    let mode = modes.get(slot).map(String::as_str);
                    let borrowed_source = matches!(actual_kinds.get(source_index),
                        Some(FactoryArgumentKind::StrBorrow));
                    if mode == Some("owned") && borrowed_source {
                        return Err(Fault::Syntax(format!(
                            "函式 {name} 的擁有型 str 參數需要明確 move")));
                    }
                    let borrow = mode == Some("borrow") && !borrowed_source;
                    args.push_str(&format!(", {}__voiles_str_arg_{depth}_{source_index}",
                        if borrow { "&" } else { "" }));
                }
                output_patches.push((offset, args));
            }
        }
        // No textual sentinel replacement: only insert at recorded UTF-8 byte
        // boundaries, from the end back, after every call has been validated.
        output_patches.sort_by_key(|(offset, _)| *offset);
        for (offset, args) in output_patches.into_iter().rev() {
            self.output.insert_str(offset, &args);
        }
        Ok(0)
    }
    fn method(&mut self) -> R {
        let TokenKind::Name(name) = self.token() else {
            return Err(Fault::Syntax("預期自舉宿主函式".into()));
        };
        if self.module.is_some() { return Err(Fault::Syntax("一般模組不能使用自舉宿主".into())); }
        if !matches!(name.as_str(), "native_target" | "parser_phase" | "local_run" | "sequence" | "sequence_is" | "native_action" | "native_term" | "native_add" | "mark_bool_return" | "is_bool_return" | "open_negations" | "close_negations" | "at_bool_group_or_call" | "bool_call" | "at_simple_local" | "simple_local" | "at_bool_value" | "bool_value" | "at" | "at_end" | "at_integer" | "at_call" | "at_module_call" | "at_field" | "at_field_write" | "at_list_local" | "at_nested_list_local" | "at_nested_dict_local" | "at_dict_local" | "at_dict_borrow" | "at_len" | "at_list_append" | "at_list_pop" | "at_dict_set" | "expect" |
                    "emit" | "name" | "function" | "parameter" | "parameter_type" | "value" |
                    "finish_function" | "call" | "argument" | "finish_call" |
                    "at_typed_int_call" | "typed_int_call" |
                    "finish_names" | "module_import" | "module_call" | "structure" | "field" |
                    "field_default" | "finish_structure" | "local" | "local_type" | "constructor" |
                    "constructor_field" | "finish_constructor" | "field_value" | "field_target" |
                    "list_local" | "list_item" | "finish_list" | "nested_list_local" |
                    "nested_row" | "nested_item" | "finish_nested_row" | "finish_nested_list" |
                    "nested_dict_local" | "nested_dict_key" | "finish_nested_dict_value" | "finish_nested_dict" |
                    "dict_local" | "dict_key" |
                    "finish_dict" | "list_len" | "list_append" |
                    "finish_list_append" | "list_pop" | "list_owner" |
                    "list_alias" | "finish_list_borrow" | "dict_owner" | "dict_selector" |
                    "dict_alias" | "finish_dict_borrow" | "dict_set" | "dict_set_key" |
                    "finish_dict_set" | "return_start" | "while_scope_start" | "while_scope_finish" | "if_scope_start" | "if_scope_else" |
                    "if_flow_scope_start" | "if_flow_return" | "if_scope_finish" | "if_has_continuation" | "try_start" | "try_handler" |
                    "try_has_continuation" | "try_flow_start" | "try_flow_handler" |
                    "exception_category" | "exception_binding" | "finish_try" | "finish_try_flow" |
                    "unsupported_try_flow" |
                    "match_start" | "match_integer_subject" |
                    "match_boolean_subject" | "match_pattern" |
                    "match_wildcard" | "finish_match_arm" | "finish_match" | "method" |
                    "at_int_local" | "at_empty_int_local" | "empty_int_local" |
                    "int_local_start" | "int_local_finish" |
                    "at_empty_int_assignment" | "empty_int_assignment_start" |
                    "at_int_assignment" | "int_assignment_start" | "int_assignment_finish" |
                    "literal" | "at_str_local" | "str_local" | "at_str_borrow_argument" | "str_borrow_argument" | "at_str_move_argument" |
                    "str_move_argument" | "at_str_literal_argument" | "str_literal_argument" |
                    "mark_str_return" | "is_str_return" |
                    "str_return_statement" | "at_str_assignment" |
                    "str_assignment" | "at_conversion" | "conversion") {
            return Err(Fault::Syntax("未知的自舉宿主函式".into()));
        }
        let ident = format!("s.{name}");
        self.cursor += 1;
        self.emit(&ident)
    }
    fn literal(&mut self) -> R {
        let value = match self.token() {
            TokenKind::Integer(n) => {
                let v = crate::syntax_shared::integer_i64(n)
                    .map_err(|_| Fault::Syntax("整數常值無效".into()))?;
                format!("{v}i64")
            }
            TokenKind::StringLiteral(s) => format!("{s:?}"),
            _ => return Err(Fault::Syntax("預期整數或字串常值".into())),
        };
        self.cursor += 1;
        self.emit(&value)
    }
}

#[cfg(not(any(voiles_bootstrap, voiles_source_seed)))]
include!("../bootstrap/compiler_seed.inc");
#[cfg(any(voiles_bootstrap, voiles_source_seed))]
include!(env!("VOILES_COMPILER_RS"));

pub fn compile_bootstrap_source(path: &Path) -> Result<String, String> {
    let source = Source::new(std::fs::read(path).map_err(|e| format!("{}：{e}", path.display()))?);
    if let Some(d) = source.lexical_diagnostics().first() {
        return Err(format!("{}：{}", path.display(), d.message));
    }
    let scanned = lexer::scan(&source);
    if let Some(d) = scanned.diagnostics.first() {
        return Err(format!("{}：{}", path.display(), d.message));
    }
    compile_tokens(path, &source, scanned.tokens)
}

/// 以自舉解析器編譯入口及其直接／間接匯入，供種子與兩代產物交叉驗證。
/// 一般公開專案仍由 `EntryProgram` 與既有四個命令處理。
pub fn compile_bootstrap_project(entry: &Path) -> Result<String, String> {
    fn visit(path: PathBuf, root: &Path, visiting: &mut Vec<PathBuf>, done: &mut BTreeSet<PathBuf>,
        signatures: &mut BTreeMap<(String, String), FunctionSignature>, output: &mut String) -> Result<(), String> {
        let path = path.canonicalize().map_err(|e| format!("{}：{e}", path.display()))?;
        if done.contains(&path) { return Ok(()); }
        if let Some(start) = visiting.iter().position(|p| p == &path) {
            let mut cycle: Vec<_> = visiting[start..].iter().map(|p| p.display().to_string()).collect();
            cycle.push(path.display().to_string());
            return Err(format!("模組循環：{}", cycle.join(" -> ")));
        }
        visiting.push(path.clone());
        let module = path.file_stem().and_then(|s| s.to_str())
            .filter(|s| is_module_name(s)).ok_or_else(|| format!("{}：模組名稱無效", path.display()))?.to_string();
        let source = Source::new(std::fs::read(&path).map_err(|e| format!("{}：{e}", path.display()))?);
        if let Some(d) = source.lexical_diagnostics().first() { return Err(format!("{}：{}", path.display(), d.message)); }
        let scanned = lexer::scan(&source);
        if let Some(d) = scanned.diagnostics.first() { return Err(format!("{}：{}", path.display(), d.message)); }
        let imports = crate::struct_stage::modules::leading_imports(&source, &scanned.tokens)
            .map_err(|d| format!("{}：{}", path.display(), d.message))?;
        for imported in &imports {
            visit(root.join(format!("{}.voil", imported.module)), root, visiting, done, signatures, output)?;
        }
        let (generated, local) = compile_tokens_in_module(&path, &source, scanned.tokens,
            module.clone(), imports.into_iter().map(|item| (item.start, item)).collect(), signatures.clone())?;
        output.push_str(&generated);
        for (name, signature) in local {
            if !name.starts_with('_') { signatures.insert((module.clone(), name), signature); }
        }
        visiting.pop();
        done.insert(path);
        Ok(())
    }

    let root = entry.parent().unwrap_or_else(|| Path::new(".")).canonicalize()
        .map_err(|e| format!("{}：{e}", entry.display()))?;
    let entry_module = entry.file_stem().and_then(|s| s.to_str())
        .filter(|s| is_module_name(s)).ok_or_else(|| format!("{}：模組名稱無效", entry.display()))?.to_string();
    let mut output = String::new();
    visit(entry.to_path_buf(), &root, &mut Vec::new(), &mut BTreeSet::new(),
        &mut BTreeMap::new(), &mut output)?;
    output.push_str(&format!("fn v_main(s: &mut Machine, depth: usize) -> R {{ v_{entry_module}_main(s, depth) }}\n"));
    Ok(output)
}

fn is_module_name(name: &str) -> bool {
    name.as_bytes().first().is_some_and(|b| b.is_ascii_alphabetic() || *b == b'_')
        && name.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_')
}

// 精簡模式可以略過換行，兩種模式都只能略過完整的行註解或多行註解。
// 如果記號起點落在註解內，即使其內容看似合法名稱也要拒絕。
fn valid_token_gap(bytes: &[u8], mut cursor: usize, start: usize) -> bool {
    while cursor < start {
        match bytes[cursor] {
            b' ' | b'\t' | b'\r' | b'\n' => cursor += 1,
            b'#' => {
                while cursor < bytes.len() && !matches!(bytes[cursor], b'\r' | b'\n') {
                    cursor += 1;
                }
            }
            b'"' if bytes[cursor..].starts_with(b"\"\"\"") => {
                cursor += 3;
                let Some(end) = bytes[cursor..].windows(3).position(|s| s == b"\"\"\"") else {
                    return false;
                };
                cursor += end + 3;
            }
            _ => return false,
        }
    }
    cursor == start
}

/// 自舉時由上一代的公開 run 入口執行 scanner.voil。Rust 只從已定位的
/// 原始切片取得詞值，並拒絕順序、字元邊界或種類不相容的記號資料。
pub fn compile_bootstrap_tokens(path: &Path, rows: &str) -> Result<String, String> {
    let bytes = std::fs::read(path).map_err(|e| format!("{}：{e}", path.display()))?;
    let source = Source::new(bytes);
    if let Some(d) = source.lexical_diagnostics().first() {
        return Err(format!("{}：{}", path.display(), d.message));
    }
    let input = std::str::from_utf8(&source.bytes).map_err(|e| e.to_string())?;
    let mut tokens = Vec::new();
    let mut previous = 0;
    let mut ended = false;
    for row in rows.lines() {
        let invalid = || format!("{}：自舉記號資料無效", path.display());
        let mut fields = row.split_ascii_whitespace();
        let mut number = || fields.next().and_then(|s| s.parse::<usize>().ok()).ok_or_else(invalid);
        let (code, start, end) = (number()?, number()?, number()?);
        if fields.next().is_some() || ended || start < previous { return Err(invalid()); }
        if start > input.len() || !valid_token_gap(input.as_bytes(), previous, start) { return Err(invalid()); }
        // 拒絕把註解開頭重新切成空字串或符號。
        if input.as_bytes()[start..].starts_with(b"\"\"\"") { return Err(invalid()); }
        let raw = input.get(start..end).ok_or_else(invalid)?;
        let kind = match code {
            1 | 2 if raw.starts_with(|c:char| c.is_ascii_alphabetic() || c == '_')
                && raw.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_') => {
                if code == 1 { TokenKind::Keyword(raw.into()) } else { TokenKind::Name(raw.into()) }
            }
            3 if !raw.is_empty() && raw.bytes().all(|b| b.is_ascii_digit()) => TokenKind::Integer(raw.into()),
            4 if raw.starts_with('"') => {
                // 字串跳脫仍由正式字串解碼器處理，只讀取此一記號的切片。
                let literal = lexer::scan(&Source::new(raw.as_bytes().to_vec()));
                if let Some(d) = literal.diagnostics.first() {return Err(format!("{}：{}",path.display(),d.message));}
                match literal.tokens.as_slice() {
                    [Token {kind: TokenKind::StringLiteral(value),end:len,..}, Token {kind:TokenKind::End,..}] if *len == raw.len() =>
                        TokenKind::StringLiteral(value.clone()),
                    _ => return Err(invalid()),
                }
            }
            5 if raw != "#" && raw.chars().count() == 1 => TokenKind::Symbol(raw.chars().next().unwrap()),
            6 if raw == "->" => TokenKind::Arrow,
            7 if matches!(raw, "\r" | "\n" | "\r\n") => TokenKind::Newline,
            9 if start == input.len() && raw.is_empty() => { ended = true; TokenKind::End }
            _ => return Err(invalid()),
        };
        previous = end;
        tokens.push(Token { kind, start, end });
    }
    if !ended { return Err(format!("{}：自舉記號缺少檔尾", path.display())); }
    compile_tokens(path, &source, tokens)
}

fn compile_tokens(path: &Path, source: &Source, tokens: Vec<Token>) -> Result<String,String> {
    compile_tokens_with_context(path, source, tokens, None, BTreeMap::new(), BTreeMap::new())
        .map(|(output, _)| output)
}

fn compile_tokens_in_module(path: &Path, source: &Source, tokens: Vec<Token>, module: String,
    imports: BTreeMap<usize, crate::struct_stage::modules::Import>, external_functions: BTreeMap<(String, String), FunctionSignature>)
    -> Result<(String, BTreeMap<String, FunctionSignature>), String> {
    compile_tokens_with_context(path, source, tokens, Some(module), imports, external_functions)
}

fn compile_tokens_with_context(path: &Path, source: &Source, tokens: Vec<Token>, module: Option<String>,
    import_headers: BTreeMap<usize, crate::struct_stage::modules::Import>, external_functions: BTreeMap<(String, String), FunctionSignature>)
    -> Result<(String, BTreeMap<String, FunctionSignature>), String> {
    let mut machine = Machine {
        tokens: tokens.into_iter().filter(|t| !matches!(t.kind, TokenKind::Newline)).collect(),
        cursor: 0, steps: 0, parser_depth: 0, sequence: None, pending_negations: Vec::new(), output: String::new(), functions: BTreeMap::new(),
        function_param_kinds: BTreeMap::new(),
        function_param_modes: BTreeMap::new(), function_return_kinds: BTreeMap::new(),
        str_factory_calls: Vec::new(), str_factory_depth: 0, current_function: None,
        calls: Vec::new(), call_stack: Vec::new(), argument_loans: Vec::new(), call_argument_uses: BTreeMap::new(),
        pending_parameter: None,
        uses_text_indices: false, module, imports: BTreeSet::new(), import_headers, imported_functions: BTreeMap::new(), external_functions,
        structures: BTreeMap::new(), current_structure: None, pending_field: None,
        locals: BTreeMap::new(), alias_last_use: BTreeMap::new(), pending_local: None, pending_int_local: None,
        pending_int_assignment: None, pending_constructor: None,
        constructor_fields: BTreeSet::new(), list_items: 0, nested_rows: 0,
        nested_items: 0, dict_items: 0,
        dict_keys: BTreeSet::new(), pending_list_borrows: Vec::new(), pending_dict_borrow: None,
        pending_list_append: None, pending_dict_set: None,
        pending_matches: Vec::new(), while_scopes: Vec::new(), pending_if_scopes: Vec::new(),
        pending_tries: Vec::new(), try_flow_sequence: 0,
    };
    // 每個完整宣告獨立計步，保留跨宣告的型別、呼叫及輸出修補位置。
    loop {
        let start = machine.cursor;
        machine.steps = 0;
        let result = v_main(&mut machine, 0).and_then(|status| match status {
            0 => Ok(false),
            1 if machine.cursor > start => Ok(true),
            _ => Err(Fault::Syntax("自舉宣告續讀未前進".into())),
        });
        if !result.map_err(|e| {
            let pos = source.position(machine.tokens[machine.cursor].start);
            let message = match e { Fault::Syntax(s) => s, Fault::Limit => "自舉編譯預算耗盡".into(),
                Fault::Overflow => "自舉編譯整數溢位".into(),
                Fault::Conversion => "自舉編譯轉換失敗".into() };
            format!("{}:{}:{}: {message}", path.display(), pos.line, pos.column)
        })? { break; }
    }
    let signatures = machine.functions.keys().map(|name| {
        (name.clone(), FunctionSignature {
            param_names: machine.functions.get(name).cloned().expect("declared parameter names registered"),
            param_kinds: machine.function_param_kinds.get(name)
                .cloned().expect("declared function parameters registered"),
            param_modes: machine.function_param_modes.get(name)
                .cloned().expect("declared function parameter modes registered"),
            return_kind: machine.function_return_kinds.get(name)
                .cloned().expect("declared function result registered"),
        })
    }).collect();
    if machine.uses_text_indices {
        let runtime = machine.text_runtime();
        machine.output.push_str(&format!("mod {runtime} {{\n"));
        machine.output.push_str(include_str!("grapheme_data.rs"));
        machine.output.push_str(include_str!("grapheme_boundaries.rs"));
        machine.output.push_str("pub(super) fn len(s:&str)->i64 { (boundaries(s).len()-1) as i64 }\n");
        machine.output.push_str("pub(super) fn byte(s:&str,i:i64,j:i64)->Option<i64> { let bytes=s.get(indexed_range(&boundaries(s),i)?)?.as_bytes(); Some(i64::from(bytes[offset(j,bytes.len())?])) }\n}\n");
    }
    Ok((machine.output, signatures))
}
