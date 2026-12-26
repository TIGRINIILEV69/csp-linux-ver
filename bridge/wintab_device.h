static BOOL bridge_is_pen(const XDeviceInfo *target)
{
    static const char prefix[] = "xwayland-tablet stylus:";
    const char *enabled = getenv("CSP_BRIDGE_XI2");
    return enabled && !strcmp(enabled, "1") && target->name &&
           !strncmp(target->name, prefix, sizeof(prefix) - 1);
}
