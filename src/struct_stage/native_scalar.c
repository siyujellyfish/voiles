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
        case 'F':
        case '%': {
            if (!b) break;
            __int128 q=(__int128)a/b, r=(__int128)a%b;
            if (r && ((r<0)!=(b<0))) { --q; r+=b; }
            if (op=='%') return (int64_t)r;
            if (q<=INT64_MAX && q>=INT64_MIN) return (int64_t)q;
            break;
        }
        case '^':
            if (b<0) break;
            result=1;
            while (b) {
                if ((b&1) && __builtin_mul_overflow(result,a,&result)) return raise_fault(site,EVALUATION);
                b/=2;
                if (b && __builtin_mul_overflow(a,a,&a)) return raise_fault(site,EVALUATION);
            }
            return result;
        case '/': if (b && !(a == INT64_MIN && b == -1)) return a / b; break;
    }
    return raise_fault(site, EVALUATION);
}
