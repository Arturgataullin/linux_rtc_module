#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <linux/rtc.h>

int main() {
	int fd = open("/dev/rtc1", O_RDONLY);
	if (fd < 0) {
		perror("open");
		return -1;
	}
	struct rtc_time time;
	if (read(fd, &time, sizeof(time)) < 0) {
		perror("read");
		close(fd);
		return -1;
	}
	printf(" %d:%d:%d %d-%d-%d\n", time.tm_hour, time.tm_min, time.tm_sec, time.tm_mday, time.tm_mon + 1, time.tm_year + 1900);
	close(fd);
	return 0;
}

