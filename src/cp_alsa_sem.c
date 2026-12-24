/* entry_carplay: the semaphore ALSA's dshare shares between programs is never removed by this one.
 * SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 DeathWalkeR
 *
 * The head unit's outputs are dshare devices with one ipc_key, so one semaphore set serves this program and BMW's
 * players. alsa-lib 1.0.27.2, when an open fails (the channel is held by another program: pcm_dshare.c, "destination
 * channel specified in bindings is already used"), removes that set without looking for other users
 * (snd_pcm_direct_semaphore_discard: semctl IPC_RMID). The next program that closes its PCM then calls abort()
 * (snd_pcm_direct_semaphore_final). That the unit restarts after it was found by the oguzkarcan project (its issue
 * #51); the code here is ours, written from alsa-lib's source.
 *
 * The program's own semctl comes before libc's for libasound too. IPC_RMID is refused: alsa-lib then only releases its
 * lock (`if (snd_pcm_direct_semaphore_discard(dshare) < 0) snd_pcm_direct_semaphore_up(...)`), and the set stays for
 * the others. A set left after the last user is taken again by the next one. This program has no semaphore of its own.
 */
#include <dlfcn.h>
#include <errno.h>
#include <stdarg.h>
#include <sys/ipc.h>
#include <sys/sem.h>

union sem_arg {   /* the caller's union semun: one word */
    int val;
    void* ptr;
};

__attribute__((visibility("default"), used)) int semctl(int semid, int semnum, int cmd, ...)
{
    static int (*next)(int, int, int, ...);
    union sem_arg a;
    va_list ap;
    if (cmd == IPC_RMID) {
        errno = EPERM;
        return -1;
    }
    va_start(ap, cmd);
    a = va_arg(ap, union sem_arg);
    va_end(ap);
    if (!next) {
        void* p = dlsym(RTLD_NEXT, "semctl");
        if (!p) {
            errno = ENOSYS;
            return -1;
        }
        *(void**)&next = p;
    }
    return next(semid, semnum, cmd, a);
}
