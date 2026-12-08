/* 這個驅動只提供詞彙與發射動作；語法決策由 voiles 產物執行。 */
#define _XOPEN_SOURCE 700
#include "seed_support.h"
#include "native_build.h"
#include "seed_runtime.h"

extern int64_t voiles_seed_entry(SeedMachine *);
#include "parser_host.h"
static void parse_program(void) {
    SeedMachine s={.host=parser_dispatch};
    if(voiles_seed_entry(&s)!=0) error("種子解析失敗");
}
#include "seed_driver.h"
