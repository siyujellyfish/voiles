/* 這個驅動只提供詞彙與發射動作；語法決策由 voiles 產物執行。 */
#define _XOPEN_SOURCE 700
#define VOILES_SOURCE_DRIVER
#include "seed_support.h"
#include "native_build.h"
#include "seed_runtime.h"

#include "parser_host.h"
static void parse_program(void) {
    int resume=0;
    SeedMachine s={.host=parser_dispatch,.context=&resume};
    if(run_source_unit(voiles_seed_entry,s,&resume,1)!=0 || !at_end()) error("種子解析失敗");
}
#include "seed_driver.h"
