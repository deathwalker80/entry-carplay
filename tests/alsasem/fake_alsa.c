/* the semaphore calls of alsa-lib 1.0.27.2's dshare (src/pcm/pcm_direct.h), as a shared library like libasound */
#include <errno.h>
#include <sys/ipc.h>
#include <sys/sem.h>

static int down(int id)
{
    struct sembuf op[2] = {{0, 0, 0}, {0, 1, SEM_UNDO}};
    return semop(id, op, 2);
}

static int up(int id)
{
    struct sembuf op = {0, -1, SEM_UNDO | IPC_NOWAIT};
    return semop(id, &op, 1);
}

static int discard(int id)
{
    return semctl(id, 0, IPC_RMID, 0) < 0 ? -errno : 0;
}

/* snd_pcm_dshare_open with the channel already used: lock, then the _err path */
int fake_busy_open(int id)
{
    if (down(id))
        return 1;
    if (discard(id) < 0)
        up(id);
    return 0;
}

/* snd_pcm_dshare_close of a program that is not the last user: lock, then semaphore_final (abort() when it fails) */
int fake_other_close(int id)
{
    return down(id) || up(id) ? -1 : 0;
}

int fake_value(int id)
{
    return semctl(id, 0, GETVAL, 0);
}
