#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static uint64_t steps;
enum FaultKind { EVALUATION, CONVERSION };
static enum FaultKind fault_kind;
static const char *fault_site;
static const char *fault_message(void) {
    return fault_kind == CONVERSION ? "整數轉換失敗" : "運算失敗";
}
static int64_t raise_fault(const char *site, enum FaultKind kind) {
    fault_kind = kind;
    fault_site = site;
    return 0;
}

// The generated goto leaves expression temporaries through their C cleanup scopes.
#define CHECK_VALUE(expr) ({ __auto_type value = (expr); if (fault_site) goto on_error; value; })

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
    return raise_fault(site, EVALUATION);
}

typedef struct { int64_t value; int initialized; } Field;
static int64_t read_field(Field field, const char *site) {
    if (!field.initialized) return raise_fault(site, EVALUATION);
    return field.value;
}
