fn v_main(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.native_target()? != 0i64 {
Ok(v_native_program(s, depth + 1)?)
} else {
Ok(v_imports(s, depth + 1)?.checked_add(v_declarations(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.finish_names()?).ok_or(Fault::Overflow)?)
}
}
fn v_imports(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("import")? != 0i64 {
Ok(s.expect("import")?.checked_add(s.module_import()?).ok_or(Fault::Overflow)?.checked_add(v_imports(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_declarations(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at_end()? != 0i64 {
Ok(0i64)
} else {
Ok(v_declaration(s, depth + 1)?.checked_add(v_declarations(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_declaration(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("struct")? != 0i64 {
Ok(v_structure(s, depth + 1)?)
} else {
Ok(s.expect("fn")?.checked_add(s.emit("fn ")?).ok_or(Fault::Overflow)?.checked_add(s.function()?).ok_or(Fault::Overflow)?.checked_add(v_signature(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.finish_function()?).ok_or(Fault::Overflow)?.checked_add(s.emit("}\n")?).ok_or(Fault::Overflow)?)
}
}
fn v_structure(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("struct")?.checked_add(s.emit("#[derive(Clone,Copy)]\nstruct ")?).ok_or(Fault::Overflow)?.checked_add(s.structure()?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(s.emit("{\n")?).ok_or(Fault::Overflow)?.checked_add(v_fields(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.finish_structure()?).ok_or(Fault::Overflow)?.checked_add(s.emit("}\n")?).ok_or(Fault::Overflow)?)
}
fn v_fields(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
Ok(s.expect("var")?.checked_add(s.field()?).ok_or(Fault::Overflow)?.checked_add(s.expect(":")?).ok_or(Fault::Overflow)?.checked_add(s.expect("int")?).ok_or(Fault::Overflow)?.checked_add(s.expect("=")?).ok_or(Fault::Overflow)?.checked_add(s.field_default()?).ok_or(Fault::Overflow)?.checked_add(s.emit(",\n")?).ok_or(Fault::Overflow)?.checked_add(v_fields(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_signature(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("(")?.checked_add(s.emit("(s: &mut Machine, depth: usize")?).ok_or(Fault::Overflow)?.checked_add(v_parameters(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.expect("->")?).ok_or(Fault::Overflow)?.checked_add(v_return_type(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
fn v_return_type(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("str")? != 0i64 {
Ok(s.expect("str")?.checked_add(s.mark_str_return()?).ok_or(Fault::Overflow)?.checked_add(s.emit(") -> Result<String,Fault> {\ns.enter(depth)?;\n")?).ok_or(Fault::Overflow)?)
} else {
if s.at("bool")? != 0i64 {
Ok(s.expect("bool")?.checked_add(s.mark_bool_return()?).ok_or(Fault::Overflow)?.checked_add(s.emit(") -> Result<bool,Fault> {\ns.enter(depth)?;\n")?).ok_or(Fault::Overflow)?)
} else {
Ok(s.expect("int")?.checked_add(s.emit(") -> R {\ns.enter(depth)?;\n")?).ok_or(Fault::Overflow)?)
}
}
}
fn v_parameters(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(")")? != 0i64 {
Ok(0i64)
} else {
Ok(s.emit(", ")?.checked_add(s.parameter()?).ok_or(Fault::Overflow)?.checked_add(s.expect(":")?).ok_or(Fault::Overflow)?.checked_add(v_parameter_type(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_following_parameters(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_following_parameters(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(",")? != 0i64 {
Ok(s.expect(",")?.checked_add(s.emit(", ")?).ok_or(Fault::Overflow)?.checked_add(s.parameter()?).ok_or(Fault::Overflow)?.checked_add(s.expect(":")?).ok_or(Fault::Overflow)?.checked_add(v_parameter_type(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_following_parameters(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_parameter_type(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.parameter_type()?)
}
fn v_body(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("{")?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?)
}
fn v_statement(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at_simple_local()? != 0i64 {
Ok(s.simple_local()?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_int_local()? != 0i64 {
Ok(s.int_local_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_local_finish()?).ok_or(Fault::Overflow)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_empty_int_assignment()? != 0i64 {
Ok(s.empty_int_assignment_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_assignment_finish()?).ok_or(Fault::Overflow)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_int_assignment()? != 0i64 {
Ok(s.int_assignment_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_assignment_finish()?).ok_or(Fault::Overflow)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_str_local()? != 0i64 {
Ok(s.str_local()?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at("var")? != 0i64 {
Ok(v_local(s, depth + 1)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_str_assignment()? != 0i64 {
Ok(s.str_assignment()?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_field_write()? != 0i64 {
Ok(s.field_target()?.checked_add(s.expect("=")?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.emit(";\n")?).ok_or(Fault::Overflow)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at("with")? != 0i64 {
if s.at_dict_borrow()? != 0i64 {
Ok(v_dict_borrow(s, depth + 1)?)
} else {
Ok(v_list_borrow(s, depth + 1)?)
}
} else {
if s.at("try")? != 0i64 {
Ok(v_try_statement(s, depth + 1)?)
} else {
if s.at("match")? != 0i64 {
Ok(v_match_statement(s, depth + 1)?)
} else {
if s.at("return")? != 0i64 {
if s.is_str_return()? != 0i64 {
Ok(s.str_return_statement()?)
} else {
Ok(s.expect("return")?.checked_add(s.return_start()?).ok_or(Fault::Overflow)?.checked_add(v_return_value(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.emit(")\n")?).ok_or(Fault::Overflow)?)
}
} else {
Ok(v_control(s, depth + 1)?)
}
}
}
}
}
}
}
}
}
}
}
}
}
fn v_try_statement(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.try_has_continuation()? != 0i64 {
Ok(s.expect("try")?.checked_add(s.try_flow_start()?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_try_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.try_flow_handler()?).ok_or(Fault::Overflow)?.checked_add(s.expect("except")?).ok_or(Fault::Overflow)?.checked_add(s.exception_category()?).ok_or(Fault::Overflow)?.checked_add(v_exception_binding(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_try_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.finish_try_flow()?).ok_or(Fault::Overflow)?.checked_add(v_after_try(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(s.expect("try")?.checked_add(s.try_start()?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.try_handler()?).ok_or(Fault::Overflow)?.checked_add(s.expect("except")?).ok_or(Fault::Overflow)?.checked_add(s.exception_category()?).ok_or(Fault::Overflow)?.checked_add(v_exception_binding(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.finish_try()?).ok_or(Fault::Overflow)?.checked_add(v_after_try(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_try_flow_body(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
if s.at_simple_local()? != 0i64 {
Ok(s.simple_local()?.checked_add(v_try_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_int_local()? != 0i64 {
Ok(s.int_local_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_local_finish()?).ok_or(Fault::Overflow)?.checked_add(v_try_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_empty_int_assignment()? != 0i64 {
Ok(s.empty_int_assignment_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_assignment_finish()?).ok_or(Fault::Overflow)?.checked_add(v_try_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_int_assignment()? != 0i64 {
Ok(s.int_assignment_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_assignment_finish()?).ok_or(Fault::Overflow)?.checked_add(v_try_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_str_local()? != 0i64 {
Ok(s.str_local()?.checked_add(v_try_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_str_assignment()? != 0i64 {
Ok(s.str_assignment()?.checked_add(v_try_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(s.unsupported_try_flow()?)
}
}
}
}
}
}
}
}
fn v_exception_binding(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("as")? != 0i64 {
Ok(s.expect("as")?.checked_add(s.exception_binding()?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_after_try(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
Ok(v_statement(s, depth + 1)?)
}
}
fn v_match_statement(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("match")?.checked_add(s.match_start()?).ok_or(Fault::Overflow)?.checked_add(s.expect("(")?).ok_or(Fault::Overflow)?.checked_add(v_match_subject(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.emit(" {\n")?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_match_arms(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.finish_match()?).ok_or(Fault::Overflow)?.checked_add(v_after_match(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
fn v_match_subject(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("true")? != 0i64 {
Ok(s.match_boolean_subject()?)
} else {
if s.at("false")? != 0i64 {
Ok(s.match_boolean_subject()?)
} else {
Ok(s.match_integer_subject()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
}
fn v_match_arms(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
Ok(s.expect("case")?.checked_add(v_match_pattern(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_match_arm_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.finish_match_arm()?).ok_or(Fault::Overflow)?.checked_add(v_match_arms(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_match_arm_body(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
if s.at_simple_local()? != 0i64 {
Ok(s.simple_local()?.checked_add(v_match_arm_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_int_local()? != 0i64 {
Ok(s.int_local_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_local_finish()?).ok_or(Fault::Overflow)?.checked_add(v_match_arm_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_empty_int_assignment()? != 0i64 {
Ok(s.empty_int_assignment_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_assignment_finish()?).ok_or(Fault::Overflow)?.checked_add(v_match_arm_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_int_assignment()? != 0i64 {
Ok(s.int_assignment_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_assignment_finish()?).ok_or(Fault::Overflow)?.checked_add(v_match_arm_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_str_local()? != 0i64 {
Ok(s.str_local()?.checked_add(v_match_arm_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_str_assignment()? != 0i64 {
Ok(s.str_assignment()?.checked_add(v_match_arm_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(v_statement(s, depth + 1)?)
}
}
}
}
}
}
}
}
fn v_match_pattern(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("_")? != 0i64 {
Ok(s.match_wildcard()?)
} else {
Ok(s.match_pattern()?)
}
}
fn v_after_match(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
Ok(v_statement(s, depth + 1)?)
}
}
fn v_list_borrow(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("with")?.checked_add(s.list_owner()?).ok_or(Fault::Overflow)?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.expect("as")?).ok_or(Fault::Overflow)?.checked_add(s.list_alias()?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.finish_list_borrow()?).ok_or(Fault::Overflow)?.checked_add(v_after_list_borrow(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
fn v_dict_borrow(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("with")?.checked_add(s.dict_owner()?).ok_or(Fault::Overflow)?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(s.dict_selector()?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.expect("as")?).ok_or(Fault::Overflow)?.checked_add(s.dict_alias()?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.finish_dict_borrow()?).ok_or(Fault::Overflow)?.checked_add(v_after_list_borrow(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
fn v_after_list_borrow(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
Ok(v_statement(s, depth + 1)?)
}
}
fn v_local(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at_nested_dict_local()? != 0i64 {
Ok(v_nested_dict_local(s, depth + 1)?)
} else {
if s.at_nested_list_local()? != 0i64 {
Ok(v_nested_list_local(s, depth + 1)?)
} else {
if s.at_list_local()? != 0i64 {
Ok(v_list_local(s, depth + 1)?)
} else {
if s.at_dict_local()? != 0i64 {
Ok(v_dict_local(s, depth + 1)?)
} else {
Ok(v_struct_local(s, depth + 1)?)
}
}
}
}
}
fn v_struct_local(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("var")?.checked_add(s.local()?).ok_or(Fault::Overflow)?.checked_add(s.expect(":")?).ok_or(Fault::Overflow)?.checked_add(s.local_type()?).ok_or(Fault::Overflow)?.checked_add(s.expect("=")?).ok_or(Fault::Overflow)?.checked_add(s.constructor()?).ok_or(Fault::Overflow)?.checked_add(s.expect("(")?).ok_or(Fault::Overflow)?.checked_add(v_constructor_arguments(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.finish_constructor()?).ok_or(Fault::Overflow)?.checked_add(s.emit(";\n")?).ok_or(Fault::Overflow)?)
}
fn v_list_local(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("var")?.checked_add(s.list_local()?).ok_or(Fault::Overflow)?.checked_add(s.expect(":")?).ok_or(Fault::Overflow)?.checked_add(s.expect("list")?).ok_or(Fault::Overflow)?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(s.expect("int")?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.expect("=")?).ok_or(Fault::Overflow)?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(v_list_items(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.finish_list()?).ok_or(Fault::Overflow)?.checked_add(s.emit(";\n")?).ok_or(Fault::Overflow)?)
}
fn v_list_items(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("]")? != 0i64 {
Ok(0i64)
} else {
Ok(s.list_item()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_following_list_items(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_following_list_items(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(",")? != 0i64 {
Ok(s.expect(",")?.checked_add(s.list_item()?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_following_list_items(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_nested_list_local(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("var")?.checked_add(s.nested_list_local()?).ok_or(Fault::Overflow)?.checked_add(s.expect(":")?).ok_or(Fault::Overflow)?.checked_add(s.expect("list")?).ok_or(Fault::Overflow)?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(s.expect("list")?).ok_or(Fault::Overflow)?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(s.expect("int")?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.expect("=")?).ok_or(Fault::Overflow)?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(v_nested_rows(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.finish_nested_list()?).ok_or(Fault::Overflow)?.checked_add(s.emit(";\n")?).ok_or(Fault::Overflow)?)
}
fn v_nested_rows(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("]")? != 0i64 {
Ok(0i64)
} else {
Ok(s.nested_row()?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(v_nested_items(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.finish_nested_row()?).ok_or(Fault::Overflow)?.checked_add(v_following_nested_rows(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_following_nested_rows(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(",")? != 0i64 {
Ok(s.expect(",")?.checked_add(s.nested_row()?).ok_or(Fault::Overflow)?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(v_nested_items(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.finish_nested_row()?).ok_or(Fault::Overflow)?.checked_add(v_following_nested_rows(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_nested_items(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("]")? != 0i64 {
Ok(0i64)
} else {
Ok(s.nested_item()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_following_nested_items(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_following_nested_items(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(",")? != 0i64 {
Ok(s.expect(",")?.checked_add(s.nested_item()?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_following_nested_items(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_dict_local(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("var")?.checked_add(s.dict_local()?).ok_or(Fault::Overflow)?.checked_add(s.expect(":")?).ok_or(Fault::Overflow)?.checked_add(s.expect("dict")?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(s.expect("str")?).ok_or(Fault::Overflow)?.checked_add(s.expect(",")?).ok_or(Fault::Overflow)?.checked_add(s.expect("int")?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.expect("=")?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_dict_items(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.finish_dict()?).ok_or(Fault::Overflow)?.checked_add(s.emit(";\n")?).ok_or(Fault::Overflow)?)
}
fn v_dict_items(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
Ok(s.dict_key()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.emit(")")?).ok_or(Fault::Overflow)?.checked_add(v_following_dict_items(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_following_dict_items(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(",")? != 0i64 {
Ok(s.expect(",")?.checked_add(s.dict_key()?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.emit(")")?).ok_or(Fault::Overflow)?.checked_add(v_following_dict_items(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_nested_dict_local(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("var")?.checked_add(s.nested_dict_local()?).ok_or(Fault::Overflow)?.checked_add(s.expect(":")?).ok_or(Fault::Overflow)?.checked_add(s.expect("dict")?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(s.expect("str")?).ok_or(Fault::Overflow)?.checked_add(s.expect(",")?).ok_or(Fault::Overflow)?.checked_add(s.expect("list")?).ok_or(Fault::Overflow)?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(s.expect("int")?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.expect("=")?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_nested_dict_items(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.finish_nested_dict()?).ok_or(Fault::Overflow)?.checked_add(s.emit(";\n")?).ok_or(Fault::Overflow)?)
}
fn v_nested_dict_items(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
Ok(s.nested_dict_key()?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(v_nested_items(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.finish_nested_dict_value()?).ok_or(Fault::Overflow)?.checked_add(v_following_nested_dict_items(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_following_nested_dict_items(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(",")? != 0i64 {
Ok(s.expect(",")?.checked_add(s.nested_dict_key()?).ok_or(Fault::Overflow)?.checked_add(s.expect("[")?).ok_or(Fault::Overflow)?.checked_add(v_nested_items(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("]")?).ok_or(Fault::Overflow)?.checked_add(s.finish_nested_dict_value()?).ok_or(Fault::Overflow)?.checked_add(v_following_nested_dict_items(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_constructor_arguments(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(")")? != 0i64 {
Ok(0i64)
} else {
Ok(s.constructor_field()?.checked_add(s.expect("=")?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_following_constructor_arguments(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_following_constructor_arguments(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(",")? != 0i64 {
Ok(s.expect(",")?.checked_add(v_constructor_tail(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_constructor_tail(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(")")? != 0i64 {
Ok(0i64)
} else {
Ok(s.constructor_field()?.checked_add(s.expect("=")?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_following_constructor_arguments(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_control(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("while")? != 0i64 {
Ok(v_while_block(s, depth + 1)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.if_has_continuation()? != 0i64 {
Ok(v_continuing_if(s, depth + 1)?.checked_add(v_statement(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(v_condition(s, depth + 1)?.checked_add(s.if_scope_start()?).ok_or(Fault::Overflow)?.checked_add(v_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("else")?).ok_or(Fault::Overflow)?.checked_add(s.if_scope_else()?).ok_or(Fault::Overflow)?.checked_add(s.emit("} else {\n")?).ok_or(Fault::Overflow)?.checked_add(v_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.if_scope_finish()?).ok_or(Fault::Overflow)?.checked_add(s.emit("}\n")?).ok_or(Fault::Overflow)?)
}
}
}
fn v_continuing_if(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(v_condition(s, depth + 1)?.checked_add(s.if_flow_scope_start()?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_if_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(v_if_flow_else(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.if_scope_finish()?).ok_or(Fault::Overflow)?.checked_add(s.emit("}\n")?).ok_or(Fault::Overflow)?)
}
fn v_if_flow_else(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("else")? != 0i64 {
Ok(s.expect("else")?.checked_add(s.if_scope_else()?).ok_or(Fault::Overflow)?.checked_add(s.emit("} else {\n")?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(v_if_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?)
} else {
Ok(s.if_scope_else()?)
}
}
fn v_if_flow_body(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("return")? != 0i64 {
if s.is_str_return()? != 0i64 {
Ok(s.if_flow_return()?.checked_add(s.str_return_statement()?).ok_or(Fault::Overflow)?)
} else {
Ok(s.if_flow_return()?.checked_add(s.expect("return")?).ok_or(Fault::Overflow)?.checked_add(s.emit("Ok(")?).ok_or(Fault::Overflow)?.checked_add(v_return_value(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.emit(")\n")?).ok_or(Fault::Overflow)?)
}
} else {
if s.at("if")? != 0i64 {
Ok(v_continuing_if(s, depth + 1)?.checked_add(v_if_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(v_if_flow_declarations(s, depth + 1)?)
}
}
}
fn v_if_flow_declarations(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at_simple_local()? != 0i64 {
Ok(s.simple_local()?.checked_add(v_if_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_int_local()? != 0i64 {
Ok(s.int_local_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_local_finish()?).ok_or(Fault::Overflow)?.checked_add(v_if_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_empty_int_assignment()? != 0i64 {
Ok(s.empty_int_assignment_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_assignment_finish()?).ok_or(Fault::Overflow)?.checked_add(v_if_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_int_assignment()? != 0i64 {
Ok(s.int_assignment_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_assignment_finish()?).ok_or(Fault::Overflow)?.checked_add(v_if_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
if s.at_str_local()? != 0i64 {
Ok(s.str_local()?.checked_add(v_if_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(s.str_assignment()?.checked_add(v_if_flow_body(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
}
}
}
}
}
fn v_condition(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("if")?.checked_add(s.emit("if ")?).ok_or(Fault::Overflow)?.checked_add(v_comparison(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
fn v_while_block(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("while")?.checked_add(s.while_scope_start()?).ok_or(Fault::Overflow)?.checked_add(s.emit("while ")?).ok_or(Fault::Overflow)?.checked_add(v_comparison(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("{")?).ok_or(Fault::Overflow)?.checked_add(s.emit("s.enter(depth)?;\n")?).ok_or(Fault::Overflow)?.checked_add(v_actions(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect("}")?).ok_or(Fault::Overflow)?.checked_add(s.while_scope_finish()?).ok_or(Fault::Overflow)?.checked_add(s.emit("}\n")?).ok_or(Fault::Overflow)?)
}
fn v_actions(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("}")? != 0i64 {
Ok(0i64)
} else {
if s.at_simple_local()? != 0i64 {
Ok(s.simple_local()?.checked_add(v_actions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_int_local()? != 0i64 {
Ok(s.int_local_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_local_finish()?).ok_or(Fault::Overflow)?.checked_add(v_actions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_empty_int_assignment()? != 0i64 {
Ok(s.empty_int_assignment_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_assignment_finish()?).ok_or(Fault::Overflow)?.checked_add(v_actions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_int_assignment()? != 0i64 {
Ok(s.int_assignment_start()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.int_assignment_finish()?).ok_or(Fault::Overflow)?.checked_add(v_actions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at("break")? != 0i64 {
Ok(s.expect("break")?.checked_add(s.emit("break;\n")?).ok_or(Fault::Overflow)?)
} else {
if s.at("continue")? != 0i64 {
Ok(s.expect("continue")?.checked_add(s.emit("continue;\n")?).ok_or(Fault::Overflow)?)
} else {
if s.at("while")? != 0i64 {
Ok(v_while_block(s, depth + 1)?.checked_add(v_actions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_str_local()? != 0i64 {
Ok(s.str_local()?.checked_add(v_actions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at_str_assignment()? != 0i64 {
Ok(s.str_assignment()?.checked_add(v_actions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at("if")? != 0i64 {
Ok(v_continuing_if(s, depth + 1)?.checked_add(v_actions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(v_call(s, depth + 1)?.checked_add(s.emit(";\n")?).ok_or(Fault::Overflow)?.checked_add(v_actions(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
}
}
}
}
}
}
}
}
}
}
fn v_return_value(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.is_bool_return()? != 0i64 {
Ok(v_condition_value(s, depth + 1)?)
} else {
Ok(v_expression(s, depth + 1)?)
}
}
fn v_comparison(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.expect("(")?.checked_add(v_condition_value(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.emit(" {\n")?).ok_or(Fault::Overflow)?)
}
fn v_condition_value(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(v_conjunction(s, depth + 1)?.checked_add(v_more_disjunctions(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
fn v_more_disjunctions(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("or")? != 0i64 {
Ok(s.expect("or")?.checked_add(s.emit(" || ")?).ok_or(Fault::Overflow)?.checked_add(v_conjunction(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_more_disjunctions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_conjunction(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(v_boolean_operand(s, depth + 1)?.checked_add(v_more_conjunctions(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
fn v_more_conjunctions(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("and")? != 0i64 {
Ok(s.expect("and")?.checked_add(s.emit(" && ")?).ok_or(Fault::Overflow)?.checked_add(v_boolean_operand(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_more_conjunctions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_boolean_operand(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("not")? != 0i64 {
Ok(s.expect("not")?.checked_add(s.emit("!(")?).ok_or(Fault::Overflow)?.checked_add(v_boolean_operand(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.emit(")")?).ok_or(Fault::Overflow)?)
} else {
if s.at_bool_value()? != 0i64 {
Ok(s.bool_value()?)
} else {
if s.at_bool_group_or_call()? != 0i64 {
if s.at("(")? != 0i64 {
Ok(s.expect("(")?.checked_add(s.emit("(")?).ok_or(Fault::Overflow)?.checked_add(v_condition_value(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.emit(")")?).ok_or(Fault::Overflow)?)
} else {
Ok(s.bool_call()?)
}
} else {
Ok(v_expression(s, depth + 1)?.checked_add(v_relation(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
}
}
fn v_relation(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("!=")? != 0i64 {
Ok(s.expect("!=")?.checked_add(s.emit(" != ")?).ok_or(Fault::Overflow)?)
} else {
Ok(v_equality(s, depth + 1)?)
}
}
fn v_equality(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("==")? != 0i64 {
Ok(s.expect("==")?.checked_add(s.emit(" == ")?).ok_or(Fault::Overflow)?)
} else {
Ok(v_ordering(s, depth + 1)?)
}
}
fn v_ordering(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("<=")? != 0i64 {
Ok(s.expect("<=")?.checked_add(s.emit(" <= ")?).ok_or(Fault::Overflow)?)
} else {
Ok(v_upper(s, depth + 1)?)
}
}
fn v_upper(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(">=")? != 0i64 {
Ok(s.expect(">=")?.checked_add(s.emit(" >= ")?).ok_or(Fault::Overflow)?)
} else {
Ok(v_strict(s, depth + 1)?)
}
}
fn v_strict(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("<")? != 0i64 {
Ok(s.expect("<")?.checked_add(s.emit(" < ")?).ok_or(Fault::Overflow)?)
} else {
Ok(s.expect(">")?.checked_add(s.emit(" > ")?).ok_or(Fault::Overflow)?)
}
}
fn v_expression(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(v_product(s, depth + 1)?.checked_add(v_additions(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
fn v_additions(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("+")? != 0i64 {
Ok(s.expect("+")?.checked_add(s.emit(".checked_add(")?).ok_or(Fault::Overflow)?.checked_add(v_product(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.emit(").ok_or(Fault::Overflow)?")?).ok_or(Fault::Overflow)?.checked_add(v_additions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(v_subtractions(s, depth + 1)?)
}
}
fn v_subtractions(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("-")? != 0i64 {
Ok(s.expect("-")?.checked_add(s.emit(".checked_sub(")?).ok_or(Fault::Overflow)?.checked_add(v_product(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.emit(").ok_or(Fault::Overflow)?")?).ok_or(Fault::Overflow)?.checked_add(v_additions(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_product(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(v_primary(s, depth + 1)?.checked_add(v_factors(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
fn v_factors(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("*")? != 0i64 {
Ok(s.expect("*")?.checked_add(s.emit(".checked_mul(")?).ok_or(Fault::Overflow)?.checked_add(v_primary(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.emit(").ok_or(Fault::Overflow)?")?).ok_or(Fault::Overflow)?.checked_add(v_factors(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(v_divisions(s, depth + 1)?)
}
}
fn v_divisions(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("/")? != 0i64 {
Ok(s.expect("/")?.checked_add(s.emit(".checked_div(")?).ok_or(Fault::Overflow)?.checked_add(v_primary(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.emit(").ok_or(Fault::Overflow)?")?).ok_or(Fault::Overflow)?.checked_add(v_factors(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_primary(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("(")? != 0i64 {
Ok(s.expect("(")?.checked_add(s.emit("(")?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.emit(")")?).ok_or(Fault::Overflow)?)
} else {
Ok(v_atom(s, depth + 1)?)
}
}
fn v_atom(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at_conversion()? != 0i64 {
Ok(s.conversion()?)
} else {
if s.at_integer()? != 0i64 {
Ok(s.literal()?)
} else {
if s.at("host")? != 0i64 {
Ok(v_call(s, depth + 1)?)
} else {
if s.at_len()? != 0i64 {
Ok(s.list_len()?)
} else {
if s.at_dict_set()? != 0i64 {
Ok(s.dict_set()?.checked_add(s.dict_set_key()?).ok_or(Fault::Overflow)?.checked_add(s.expect(",")?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.finish_dict_set()?).ok_or(Fault::Overflow)?)
} else {
if s.at_list_append()? != 0i64 {
Ok(s.list_append()?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.finish_list_append()?).ok_or(Fault::Overflow)?)
} else {
if s.at_list_pop()? != 0i64 {
Ok(s.list_pop()?)
} else {
if s.at_module_call()? != 0i64 {
Ok(v_call(s, depth + 1)?)
} else {
if s.at_call()? != 0i64 {
Ok(v_call(s, depth + 1)?)
} else {
if s.at_field()? != 0i64 {
Ok(s.field_value()?)
} else {
Ok(s.value()?)
}
}
}
}
}
}
}
}
}
}
}
fn v_call(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("host")? != 0i64 {
Ok(s.expect("host")?.checked_add(s.expect(".")?).ok_or(Fault::Overflow)?.checked_add(s.method()?).ok_or(Fault::Overflow)?.checked_add(s.expect("(")?).ok_or(Fault::Overflow)?.checked_add(s.emit("(")?).ok_or(Fault::Overflow)?.checked_add(v_host_arguments(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.emit(")?")?).ok_or(Fault::Overflow)?)
} else {
if s.at_typed_int_call()? != 0i64 {
Ok(s.typed_int_call()?)
} else {
if s.at_module_call()? != 0i64 {
Ok(s.module_call()?.checked_add(s.expect("(")?).ok_or(Fault::Overflow)?.checked_add(s.emit("(s, depth + 1")?).ok_or(Fault::Overflow)?.checked_add(v_call_arguments(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.finish_call()?).ok_or(Fault::Overflow)?.checked_add(s.emit(")?")?).ok_or(Fault::Overflow)?)
} else {
Ok(s.call()?.checked_add(s.expect("(")?).ok_or(Fault::Overflow)?.checked_add(s.emit("(s, depth + 1")?).ok_or(Fault::Overflow)?.checked_add(v_call_arguments(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.expect(")")?).ok_or(Fault::Overflow)?.checked_add(s.finish_call()?).ok_or(Fault::Overflow)?.checked_add(s.emit(")?")?).ok_or(Fault::Overflow)?)
}
}
}
}
fn v_host_arguments(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(")")? != 0i64 {
Ok(0i64)
} else {
Ok(s.literal()?)
}
}
fn v_call_arguments(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(")")? != 0i64 {
Ok(0i64)
} else {
Ok(v_one_argument(s, depth + 1)?.checked_add(v_following_arguments(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_following_arguments(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at(",")? != 0i64 {
Ok(s.expect(",")?.checked_add(v_one_argument(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_following_arguments(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_one_argument(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at_str_borrow_argument()? != 0i64 {
Ok(s.str_borrow_argument()?)
} else {
if s.at_str_move_argument()? != 0i64 {
Ok(s.str_move_argument()?)
} else {
if s.at_str_literal_argument()? != 0i64 {
Ok(s.str_literal_argument()?)
} else {
Ok(s.argument()?.checked_add(s.emit(", ")?).ok_or(Fault::Overflow)?.checked_add(v_expression(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
}
}
fn v_native_program(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("import")? != 0i64 {
Ok(s.native_action("import")?.checked_add(v_native_declarations(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(v_native_declarations(s, depth + 1)?)
}
}
fn v_native_declarations(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at_end()? != 0i64 {
Ok(0i64)
} else {
if s.at("var")?.checked_add(s.at("const")?).ok_or(Fault::Overflow)? != 0i64 {
Ok(s.native_action("single_global")?.checked_add(v_native_declarations(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at("struct")? != 0i64 {
Ok(s.native_action("record")?.checked_add(v_native_declarations(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(s.native_action("function")?.checked_add(v_native_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.native_action("end")?).ok_or(Fault::Overflow)?.checked_add(v_native_declarations(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
}
}
fn v_native_body(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.native_action("open")?.checked_add(v_native_bindings(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_native_statement(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.native_action("close")?).ok_or(Fault::Overflow)?)
}
fn v_native_statement(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("match")? != 0i64 {
Ok(s.native_action("match")?)
} else {
Ok(v_native_statement_other(s, depth + 1)?)
}
}
fn v_native_statement_other(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("with")? != 0i64 {
Ok(s.native_action("with")?)
} else {
if s.at("try")? != 0i64 {
Ok(s.native_action("try")?)
} else {
if s.at("return")? != 0i64 {
Ok(s.native_action("return")?.checked_add(v_native_returned_value(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.native_action("return_end")?).ok_or(Fault::Overflow)?)
} else {
Ok(s.native_action("if")?.checked_add(v_native_condition(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(v_native_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.native_action("else")?).ok_or(Fault::Overflow)?.checked_add(v_native_body(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.native_action("end")?).ok_or(Fault::Overflow)?)
}
}
}
}
fn v_native_returned_value(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.is_bool_return()? != 0i64 {
Ok(s.native_action("bool_result")?)
} else {
Ok(s.native_term("result")?.checked_add(v_native_result_tail(s, depth + 1)?).ok_or(Fault::Overflow)?)
}
}
fn v_native_condition(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at_bool_value()? != 0i64 {
Ok(s.native_action("bool_branch")?)
} else {
Ok(s.native_term("left")?.checked_add(v_native_left_tail(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.native_action("compare")?).ok_or(Fault::Overflow)?.checked_add(s.native_term("right")?).ok_or(Fault::Overflow)?.checked_add(v_native_right_tail(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.native_action("branch")?).ok_or(Fault::Overflow)?)
}
}
fn v_native_left_tail(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("+")?.checked_add(s.at("-")?).ok_or(Fault::Overflow)? != 0i64 {
Ok(s.native_add("left")?.checked_add(v_native_left_tail(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_native_right_tail(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("+")?.checked_add(s.at("-")?).ok_or(Fault::Overflow)? != 0i64 {
Ok(s.native_add("right")?.checked_add(v_native_right_tail(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_native_result_tail(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("+")?.checked_add(s.at("-")?).ok_or(Fault::Overflow)? != 0i64 {
Ok(s.native_add("result")?.checked_add(v_native_result_tail(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
fn v_native_bindings(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at_simple_local()? != 0i64 {
Ok(s.simple_local()?.checked_add(v_native_bindings(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(v_native_int_bindings(s, depth + 1)?)
}
}
fn v_native_int_bindings(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("var")? != 0i64 {
Ok(v_native_binding(s, depth + 1)?.checked_add(v_native_bindings(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
if s.at("const")? != 0i64 {
Ok(v_native_binding(s, depth + 1)?.checked_add(v_native_bindings(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
}
fn v_native_binding(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
Ok(s.native_action("local")?.checked_add(s.native_term("init")?).ok_or(Fault::Overflow)?.checked_add(v_native_init_tail(s, depth + 1)?).ok_or(Fault::Overflow)?.checked_add(s.native_action("local_end")?).ok_or(Fault::Overflow)?)
}
fn v_native_init_tail(s: &mut Machine, depth: usize) -> R {
s.enter(depth)?;
if s.at("+")?.checked_add(s.at("-")?).ok_or(Fault::Overflow)? != 0i64 {
Ok(s.native_add("init")?.checked_add(v_native_init_tail(s, depth + 1)?).ok_or(Fault::Overflow)?)
} else {
Ok(0i64)
}
}
