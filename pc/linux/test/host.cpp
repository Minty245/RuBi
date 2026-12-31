// Test stand-in for vrserver: loads the two drivers, starts RuBi's, then lets the stand-in Steam Link stream.
// host <rubi.so | -> <driver_vrlink.so> <pictures> <view width> <pictures between stream restarts, 0 = none>
#include <openvr_driver.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
int main(int c, char **v)
{
	if (c < 6) return 1;
	auto go = [](void *l) { auto f = (void *(*)(const char *, int *))dlsym(l, "HmdDriverFactory"); int rc = 0; auto p = (vr::IServerTrackedDeviceProvider *)f(vr::IServerTrackedDeviceProvider_Version, &rc); if (p) p->Init(nullptr); return p; };
	auto open = [](const char *f) { void *l = dlopen(f, RTLD_NOW | RTLD_LOCAL); if (!l) { fprintf(stderr, "%s\n", dlerror()); exit(2); } return l; };
	void *l = open(v[2]); vr::IServerTrackedDeviceProvider *p = strcmp(v[1], "-") ? go(open(v[1])) : nullptr;
	if (p) p->RunFrame();
	((void (*)(int, unsigned, int))dlsym(l, "Activate"))(atoi(v[3]), atoi(v[4]), atoi(v[5]));
	if (p) p->Cleanup();
}
