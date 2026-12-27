#include <fcntl.h>
#include <unistd.h>

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    int fd = open("/tmp/wd_ping", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return 1;
    ssize_t n = write(fd, "1\n", 2);
    close(fd);
    return n == 2 ? 0 : 1;
}
