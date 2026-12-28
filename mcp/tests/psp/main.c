/* Manual on-device visual test. Load RemoteJoy before this homebrew. */
#include <pspkernel.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <stdio.h>
PSP_MODULE_INFO("McpCounter", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);
PSP_HEAP_SIZE_KB(256);

static int exit_callback(int arg1, int arg2, void *common)
{
	(void)arg1;
	(void)arg2;
	(void)common;
	sceKernelExitGame();
	return 0;
}

static void paint(unsigned count, int held, int extreme)
{
	pspDebugScreenSetBackColor(count % 2 ? 0x00304000 : 0x00102040);
	pspDebugScreenClear();
	pspDebugScreenSetXY(4, 4);
	pspDebugScreenPrintf("CROSS count %u    %s\n    Analog excursion %s", count,
						 held ? "HELD" : "RELEASED", extreme ? "YES" : "NO");
	const unsigned colors[] = {0x0000ff, 0x00ff00, 0xff0000, 0xffffff};
	for (int i = 0; i < 4; i++)
		for (int x = 0; x < 16; x += 8)
			for (int y = 0; y < 16; y += 8)
				pspDebugScreenPutChar((i & 1 ? 464 : 0) + x, (i & 2 ? 256 : 0) + y, colors[i], '#');
}

int main(void)
{
	int cb = sceKernelCreateCallback("counter-exit", exit_callback, NULL);
	if (cb >= 0)
		sceKernelRegisterExitCallback(cb);
	pspDebugScreenInit();
	sceCtrlSetSamplingCycle(0);
	sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
	unsigned count = 0;
	int held = 0, extreme = 0;
	paint(0, 0, 0);
	for (;;)
	{
		sceDisplayWaitVblankStartCB();
		SceCtrlData pad;
		if (sceCtrlPeekBufferPositive(&pad, 1) <= 0)
			continue;
		int next = !!(pad.Buttons & PSP_CTRL_CROSS);
		int moved = extreme || pad.Lx < 32 || pad.Lx > 223 || pad.Ly < 32 || pad.Ly > 223;
		if (next == held && moved == extreme)
			continue;
		if (next && !held)
			count++;
		held = next;
		extreme = moved;
		paint(count, held, extreme);
		printf("counter=%u held=%d analog=%d\n", count, held, extreme);
		fflush(stdout);
	}
}
