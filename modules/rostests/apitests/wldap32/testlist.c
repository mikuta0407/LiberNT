#define STANDALONE
#include <apitest.h>

extern void func_DomainBind(void);
extern void func_EscapeFilter(void);
extern void func_PortNumber(void);
extern void func_SecurePort(void);
extern void func_SecurityOptions(void);

const struct test winetest_testlist[] =
{
    { "DomainBind", func_DomainBind },
    { "EscapeFilter", func_EscapeFilter },
    { "PortNumber", func_PortNumber },
    { "SecurePort", func_SecurePort },
    { "SecurityOptions", func_SecurityOptions },
    { 0, 0 }
};
