#include <assert.h>
#include <stdio.h>
#include "../psplink/idle_exit.h"

static void test_idle_exit(void)
{
	const int startup[] = { 1, 2 }, reordered[] = { 2, 1 }, loaded[] = { 1, 2, 3 };
	int armed = 0;
	assert(idle_modules_match(startup, 2, reordered, 2));
	assert(!idle_modules_match(startup, 2, loaded, 3));
	assert(!idle_modules_match(startup, 2, loaded + 1, 2));
	assert(!idle_modules_match(startup, 2, loaded, -1));
	assert(!idle_modules_match(startup, IDLE_MODULE_LIMIT, loaded, IDLE_MODULE_LIMIT));

	/* Ignore HOME already held at boot. Fire once per fresh press. */
	assert(!idle_home_pressed(&armed, 1, 1));
	assert(!idle_home_pressed(&armed, 1, 0));
	assert(idle_home_pressed(&armed, 1, 1));
	assert(!idle_home_pressed(&armed, 1, 1));
	assert(!idle_home_pressed(&armed, 1, 0));

	/* No exit while loaded or on a press carried across unload. */
	assert(!idle_home_pressed(&armed, 0, 1));
	assert(!idle_home_pressed(&armed, 0, 0));
	assert(!idle_home_pressed(&armed, 1, 1));
	assert(!idle_home_pressed(&armed, 1, 0));
	assert(idle_home_pressed(&armed, 1, 1));
}

int main(void)
{
	test_idle_exit();
	puts("PSPLink idle exit tests passed");
	return 0;
}
