#include <libkern/c++/OSKext.h>

extern "C" int pudding_caches_load_tmpfs(void);

int
pudding_caches_load_tmpfs(void)
{
    return OSKext::loadKextWithIdentifier("com.apple.filesystems.tmpfs", false, false);
}
