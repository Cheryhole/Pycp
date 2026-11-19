/* CAPI 契约测试：纯 C 编译与链接，验证异常不外泄、Result 错误模型、所有权。 */
#include "abi/PycpCApi.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond, msg) do { \
	if (!(cond)) { printf("FAIL: %s\n", msg); ++failures; } \
	else { printf("PASS: %s\n", msg); } \
} while (0)

int main(void) {
	Pycp_Result r;
	PycpHandle a, b;

	PycpCAPI_Initialize();

	/* 1) 工厂：Result 成功、value 非空 */
	r = PycpCAPI_Integer(7);
	CHECK(PycpCAPI_IsOk(&r) && r.value != NULL, "Integer factory");
	a = r.value;

	r = PycpCAPI_Integer(5);
	CHECK(PycpCAPI_IsOk(&r) && r.value != NULL, "Integer factory 2");
	b = r.value;

	/* 2) 运算：Add 成功，value 非空 */
	{
		Pycp_Result sum = PycpCAPI_Add(a, b);
		CHECK(PycpCAPI_IsOk(&sum) && sum.value != NULL, "Add owned result");
		PycpCAPI_Discard(&sum);
	}

	/* 3) 异常不外泄：对 Integer 加 String 是 TypeError，应返回错误码而非终止进程 */
	{
		Pycp_Result s = PycpCAPI_String("plain string");
		Pycp_Result bad = PycpCAPI_Add(a, s.value);
		CHECK(!PycpCAPI_IsOk(&bad), "Add(int,string) returns error code");
		CHECK(bad.error.code == PYCP_ERR_TYPE, "TypeError classified");
		CHECK(strlen(PycpCAPI_ErrorMessage(&bad)) > 0, "error message populated");
		PycpCAPI_Discard(&bad);
		PycpCAPI_Discard(&s);
	}

	/* 4) GetAttr 失败：Integer 无属性时应返回错误（TYPE 或 ATTRIBUTE） */
	{
		Pycp_Result g = PycpCAPI_GetAttr(a, "no_such_attribute");
		CHECK(!PycpCAPI_IsOk(&g), "GetAttr missing returns error");
		CHECK(g.error.code == PYCP_ERR_ATTRIBUTE || g.error.code == PYCP_ERR_TYPE ||
		      g.error.code == PYCP_ERR_RUNTIME, "GetAttr error code classified");
		PycpCAPI_Discard(&g);
	}

	/* 5) Discard 释放 value 并清零 */
	{
		PycpHandle saved = a;
		PycpCAPI_Decref(a); a = NULL;  /* 先释放一份，Discard 只处理 r 持有的一份 */
		r.value = saved;
		r.code = PYCP_OK;
		PycpCAPI_Discard(&r);
		CHECK(r.value == NULL, "Discard clears value");
	}

	PycpCAPI_Decref(b);
	PycpCAPI_Finalize();

	printf("CAPI test: %d failure(s)\n", failures);
	return failures == 0 ? 0 : 1;
}
