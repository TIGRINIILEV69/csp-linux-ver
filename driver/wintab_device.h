/* Xwayland names its devices "xwayland-tablet stylus:11". The eraser end is a
 * device of its own. The tablet mouse ("cursor") keeps Wine's original path. */
static BOOL bridge_is_pen(const XDeviceInfo *target)
{
    static const char *const prefixes[] = {"xwayland-tablet stylus:", "xwayland-tablet eraser:"};
    const char *enabled = getenv("CSP_BRIDGE_XI2");
    unsigned int i;
    if (!enabled || strcmp(enabled, "1") || !target->name) return FALSE;
    for (i = 0; i < 2; ++i)
        if (!strncmp(target->name, prefixes[i], strlen(prefixes[i]))) return TRUE;
    return FALSE;
}
