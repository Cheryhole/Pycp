#include <stdio.h>
#include "abi/PycpCApi.h"

int main(void) {
    int ok = 1;
    PycpCAPI_Initialize();

    Pycp_Result a = PycpCAPI_Integer(20);
    Pycp_Result b = PycpCAPI_Integer(22);
    if (!PycpCAPI_IsOk(&a) || !PycpCAPI_IsOk(&b)) ok = 0;

    if (ok) {
        Pycp_Result r = PycpCAPI_Add(a.value, b.value);
        if (!PycpCAPI_IsOk(&r)) ok = 0;
        PycpCAPI_Discard(&r);
    }

    PycpCAPI_Discard(&a);
    PycpCAPI_Discard(&b);
    PycpCAPI_Finalize();

    if (ok) {
        printf("CAPI PASS\n");
        return 0;
    }
    printf("CAPI FAIL\n");
    return 1;
}
