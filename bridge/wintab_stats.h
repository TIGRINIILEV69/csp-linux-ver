/* Included only by the optional Wine X11 build. Fixed-size counters are mapped
 * once. The input callback never writes a log, blocks on a reader or opens IPC. */
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/mman.h>
#include <pthread.h>

static unsigned int *bridge_counts;
static pthread_once_t bridge_once = PTHREAD_ONCE_INIT;

static void bridge_prepare(void)
{
    const char *base = getenv("CSP_BRIDGE_WINTAB_COUNTERS");
    const size_t size = BRIDGE_COUNTERS * sizeof(*bridge_counts);
    char path[4096];
    int fd, length;
    void *mapping;
    if (!base || base[0] != '/') return;
    length = snprintf(path, sizeof(path), "%s-%ld", base, (long)getpid());
    if (length <= 0 || length >= sizeof(path)) return;
    fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return;
    if (!ftruncate(fd, size))
    {
        mapping = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (mapping != MAP_FAILED) __atomic_store_n(&bridge_counts, mapping, __ATOMIC_RELEASE);
    }
    close(fd);
}

void bridge_count(enum bridge_counter item)
{
    unsigned int *counts = __atomic_load_n(&bridge_counts, __ATOMIC_ACQUIRE);
    if (counts) __atomic_fetch_add(counts + item, 1, __ATOMIC_RELAXED);
}
