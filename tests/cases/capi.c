#include <stdio.h>
#include <string.h>
#include "abi/PycpCApi.h"

int main(void) {
    int ok = 1;
    Pycp_Result init = PycpCAPI_InitializeEx();
    if (!PycpCAPI_IsOk(&init)) ok = 0;

    Pycp_Result a = PycpCAPI_Integer(20);
    Pycp_Result b = PycpCAPI_Integer(22);
    if (!PycpCAPI_IsOk(&a) || !PycpCAPI_IsOk(&b)) ok = 0;

    if (ok) {
        Pycp_Result r = PycpCAPI_Add(a.value, b.value);
        if (!PycpCAPI_IsOk(&r)) ok = 0;
        PycpCAPI_Discard(&r);
    }

    /* 空句柄 / 非法参数必须返回确定错误码而非崩溃。 */
    if (ok) {
        Pycp_Result r = PycpCAPI_Add(NULL, b.value);
        if (PycpCAPI_IsOk(&r) || r.code != PYCP_ERR_TYPE ||
            strcmp(PycpCAPI_ErrorMessage(&r), "") == 0) ok = 0;
        PycpCAPI_Discard(&r);

        r = PycpCAPI_Iterator(NULL);
        if (PycpCAPI_IsOk(&r) || r.code != PYCP_ERR_TYPE) ok = 0;
        PycpCAPI_Discard(&r);

        r = PycpCAPI_Next(NULL);
        if (PycpCAPI_IsOk(&r) || r.code != PYCP_ERR_TYPE) ok = 0;
        PycpCAPI_Discard(&r);

        r = PycpCAPI_Call(a.value, NULL, 1);
        if (PycpCAPI_IsOk(&r) || r.code != PYCP_ERR_VALUE) ok = 0;
        PycpCAPI_Discard(&r);

        r = PycpCAPI_CallKw(a.value, NULL, 0, a.value);
        if (PycpCAPI_IsOk(&r) || r.code != PYCP_ERR_TYPE) ok = 0;
        PycpCAPI_Discard(&r);

        r = PycpCAPI_String(NULL);
        if (PycpCAPI_IsOk(&r) || r.code != PYCP_ERR_VALUE) ok = 0;
        PycpCAPI_Discard(&r);
    }

    /* 模块 / 环境查找返回 Owned（缓存对象补引用）；Discard 不得破坏缓存。 */
    if (ok) {
        Pycp_Result im1 = PycpCAPI_ImportModule("io");
        Pycp_Result im2 = PycpCAPI_ImportModule("io");
        if (!PycpCAPI_IsOk(&im1) || !PycpCAPI_IsOk(&im2) ||
            im1.value != im2.value) ok = 0;
        PycpCAPI_Discard(&im1);
        PycpCAPI_Discard(&im2);

        PycpEnvHandle env = PycpCAPI_Env_New();
        if (env == NULL) {
            ok = 0;
        } else {
            /* 无 globals 的环境：Store 消费传入引用，Lookup 未命中返回
             * OK + NULL value（同样满足 Owned 契约，Discard 安全）。 */
            Pycp_Result sv = PycpCAPI_Integer(42);
            PycpCAPI_Env_Store(env, "x", sv.value);
            Pycp_Result lv = PycpCAPI_Env_Lookup(env, "x");
            if (!PycpCAPI_IsOk(&lv) || lv.value != NULL) ok = 0;
            PycpCAPI_Discard(&lv);
            PycpCAPI_Env_Free(env);
        }
    }

    PycpCAPI_Discard(&a);
    PycpCAPI_Discard(&b);
    Pycp_Result fin = PycpCAPI_FinalizeEx();
    if (!PycpCAPI_IsOk(&fin)) ok = 0;

    if (ok) {
        printf("CAPI PASS\n");
        return 0;
    }
    printf("CAPI FAIL\n");
    return 1;
}
