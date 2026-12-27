#ifndef PSPLINK_IDLE_EXIT_H
#define PSPLINK_IDLE_EXIT_H

#define IDLE_MODULE_LIMIT 256

/* Enumeration order can change. Reject incomplete snapshots and replacement
 * modules even when the number of loaded modules stays the same. */
static inline int idle_modules_match(const int *startup, int count, const int *current, int n)
{
	if(count <= 0 || count >= IDLE_MODULE_LIMIT || n != count)
		return 0;
	for(int i = 0; i < n; ++i)
	{
		if(current[i] == startup[i])
			continue;
		int j;
		for(j = 0; j < count && current[i] != startup[j]; ++j)
			;
		if(j == count)
			return 0;
	}
	return 1;
}

/* Only a release followed by a press while idle can trigger exit. */
static inline int idle_home_pressed(int *armed, int idle, int down)
{
	int pressed = idle && down && *armed;
	*armed = idle && !down;
	return pressed;
}

#endif
