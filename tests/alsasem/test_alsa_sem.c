/* cp_alsa_sem.c: a failed dshare open in this program leaves the shared semaphore there and unlocked */
#include <dlfcn.h>
#include <stdio.h>
#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/syscall.h>
#include <unistd.h>

static int fails;

static void check(int ok, const char* what)
{
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++fails;
}

int main(int argc, char** argv)
{
    void* lib = dlopen(argc > 1 ? argv[1] : "libfake_alsa.so", RTLD_NOW | RTLD_GLOBAL);
    int (*busy_open)(int);
    int (*other_close)(int);
    int (*value)(int);
    int id;
    if (!lib) {
        printf("%s\n", dlerror());
        return 1;
    }
    *(void**)&busy_open = dlsym(lib, "fake_busy_open");
    *(void**)&other_close = dlsym(lib, "fake_other_close");
    *(void**)&value = dlsym(lib, "fake_value");
    id = semget(IPC_PRIVATE, 1, IPC_CREAT | 0600);
    if (id < 0) {
        perror("semget");
        return 1;
    }
    check(!busy_open(id), "a failed open in this program");
    check(value(id) == 0, "the semaphore is still there, unlocked");
    check(!other_close(id), "another program's close finds it (no abort)");
    check(!busy_open(id) && value(id) == 0, "a second failed open: the same");
    /* the set is the test's own: removed past the program's semctl */
#if defined(SYS_semctl) && defined(__arm__)
    syscall(SYS_semctl, id, 0, IPC_RMID | 0x100, 0);
#elif defined(SYS_semctl)
    syscall(SYS_semctl, id, 0, IPC_RMID, 0);
#endif
    if (!fails)
        printf("ALSA SEMAPHORE TEST OK\n");
    return fails ? 1 : 0;
}
