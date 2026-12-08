/* Drop the two POSIX message queues the stock display daemon and astromenu
 * share. Run after both are stopped and before disptrans is started again, so
 * the daemon and the restarted menu recreate empty queues instead of inheriting
 * a half-finished request/reply handshake.
 *
 * ENOENT is not an error: a clean boot or a queue that was never created is
 * already the state we want.
 */
#include <errno.h>
#include <mqueue.h>

static int drop(const char *name)
{
    if (mq_unlink(name) == 0)
        return 0;
    return errno == ENOENT ? 0 : 1;
}

int main(void)
{
    int rc = drop("/game_to_switch");
    if (drop("/switch_to_game") != 0)
        rc = 1;
    return rc;
}
