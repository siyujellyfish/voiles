/* 這個驅動只提供詞彙與發射動作；語法決策由 voiles 產物執行。 */
#define _XOPEN_SOURCE 700
#include "seed_support.h"
#include "native_build.h"
#include "seed_runtime.h"

extern int64_t voiles_seed_entry(SeedMachine *);
static int64_t dispatch(void *context,const char *op,const char *arg) {
    (void)context;
    if(!strcmp(op,"at")) return at(arg);
    if(!strcmp(op,"at_end")) return at_end();
    if(!strcmp(op,"is_bool_return")) return seed_returns_bool;
    if(!strcmp(op,"at_simple_local")) return at_bool_binding();
    if(!strcmp(op,"at_bool_value")) return at_boolean_condition();
    if(!strcmp(op,"simple_local")) bool_binding();
    else if(!strcmp(op,"seed_bool_result")) boolean_result();
    else if(!strcmp(op,"seed_bool_branch")) boolean_branch();
    else if(!strcmp(op,"seed_term")) term(arg);
    else if(!strcmp(op,"seed_local")) begin_local();
    else if(!strcmp(op,"seed_local_end")) end_local();
    else if(!strcmp(op,"seed_add")) additive_term(arg);
    else if(!strcmp(op,"seed_import")) import_host();
    else if(!strcmp(op,"seed_function")) begin_function();
    else if(!strcmp(op,"seed_open")) begin_body();
    else if(!strcmp(op,"seed_close")) end_body();
    else if(!strcmp(op,"seed_return")) begin_return();
    else if(!strcmp(op,"seed_return_end")) end_return();
    else if(!strcmp(op,"seed_if")) begin_if();
    else if(!strcmp(op,"seed_compare")) comparison();
    else if(!strcmp(op,"seed_branch")) branch();
    else if(!strcmp(op,"seed_else")) alternative();
    else if(!strcmp(op,"seed_end")) close_block();
    else error("此階段無法執行該宿主操作");
    return 0;
}
static void parse_program(void) {
    SeedMachine s={.host=dispatch};
    if(voiles_seed_entry(&s)!=0) error("種子解析失敗");
}
#include "seed_driver.h"
