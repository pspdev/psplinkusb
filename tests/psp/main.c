/* A cooperative test PRX. No libc startup, exit callback or game reset. */
#include <pspkernel.h>

PSP_MODULE_INFO("LifecycleProbe", PSP_MODULE_USER, 1, 0);

static SceUID worker = -1;
static volatile int stopping;
static volatile unsigned ticks;

/* Break after the call so the compiler has saved RA on the worker stack.
 * The label marks a PC inside probe_tick without hardcoding a GCC offset. */
__attribute__((noinline)) void probe_tick(void)
{
	sceKernelDelayThread(100000);
	__asm__ volatile(".globl probe_checkpoint\nprobe_checkpoint:" ::: "memory");
	ticks++;
}

static int run(SceSize size, void *args)
{
	(void)size;
	(void)args;
	while(!stopping)
		probe_tick();
	return 0;
}

int module_start(SceSize size, void *args)
{
	(void)size;
	(void)args;
	stopping = 0;
	worker = sceKernelCreateThread("ProbeWorker", run, 0x20, 0x2000, PSP_THREAD_ATTR_USER, NULL);
	if(worker < 0)
		return 1;
	if(sceKernelStartThread(worker, 0, NULL) < 0)
	{
		sceKernelDeleteThread(worker);
		return 1;
	}
	return 0;
}

int module_stop(SceSize size, void *args)
{
	(void)size;
	(void)args;
	stopping = 1;
	SceUInt timeout = 1000000;
	if(sceKernelWaitThreadEnd(worker, &timeout) < 0 || sceKernelDeleteThread(worker) < 0)
		return 1;
	worker = -1;
	return 0;
}
