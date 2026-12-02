#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static uint64_t steps;

static void fail(const char *site, const char *message) {
    fprintf(stderr, "%s: 執行期錯誤：%s\n", site, message);
    exit(1);
}

static int64_t arithmetic(int64_t a, char op, int64_t b, const char *site) {
    int64_t result;
    switch (op) {
        case '+': if (!__builtin_add_overflow(a,b,&result)) return result; break;
        case '-': if (!__builtin_sub_overflow(a,b,&result)) return result; break;
        case '*': if (!__builtin_mul_overflow(a,b,&result)) return result; break;
        case '/': if (b && !(a == INT64_MIN && b == -1)) return a / b; break;
    }
    fail(site, "運算失敗");
    return 0;
}

typedef struct { int64_t value; int initialized; } Field;
static int64_t read_field(Field field, const char *site) {
    if (!field.initialized) fail(site, "運算失敗");
    return field.value;
}
