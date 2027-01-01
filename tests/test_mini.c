// SPDX-License-Identifier: GPL-2.0
/*
 * test_mini.c - User-space test suite for Smart Virtual Device Driver (SVD)
 *
 * Exercises /dev/mini using standard Linux system calls (open, read, write,
 * lseek, ioctl, close) and verifies data integrity, seeking, gap writes,
 * error handling, and usage statistics.
 *
 * Compile:
 *   gcc -Wall -Wextra -Iinclude tests/test_mini.c -o tests/test_mini
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "mini_ioctl.h"

#define DEVICE_PATH "/dev/mini"

static int tests_passed;
static int tests_failed;

static void report_pass(const char *name)
{
	printf("[PASS] %s\n", name);
	tests_passed++;
}

static void report_fail(const char *name, const char *reason)
{
	fprintf(stderr, "[FAIL] %s: %s\n", name, reason);
	tests_failed++;
}

int main(void)
{
	int fd;
	__u32 size = 0;
	__u32 capacity = 0;
	struct mini_device_stats base_stats;
	struct mini_device_stats cur_stats;
	__u64 expected_reads = 0;
	__u64 expected_writes = 0;
	__u64 expected_bytes_read = 0;
	__u64 expected_bytes_written = 0;

	const char *test_msg = "Hello, Smart Virtual Device!";
	size_t msg_len = strlen(test_msg);
	char read_buf[128];
	ssize_t n;
	off_t pos;

	printf("=== Smart Virtual Device Driver (SVD) User-Space Tests ===\n\n");

	/* 1. Open /dev/mini with O_RDWR */
	fd = open(DEVICE_PATH, O_RDWR);
	if (fd < 0) {
		perror("open " DEVICE_PATH);
		report_fail("open /dev/mini (O_RDWR)", strerror(errno));
		return EXIT_FAILURE;
	}
	report_pass("open /dev/mini (O_RDWR)");

	/* Capture baseline stats (do not assume 0 if module was used earlier) */
	if (ioctl(fd, MINI_IOCTL_GET_STATS, &base_stats) < 0) {
		perror("ioctl MINI_IOCTL_GET_STATS (baseline)");
		report_fail("baseline MINI_IOCTL_GET_STATS", strerror(errno));
		goto out_close;
	}
	report_pass("baseline MINI_IOCTL_GET_STATS");

	/* Start from a clean buffer */
	if (ioctl(fd, MINI_IOCTL_CLEAR) < 0) {
		perror("ioctl MINI_IOCTL_CLEAR (initial)");
		report_fail("initial MINI_IOCTL_CLEAR", strerror(errno));
		goto out_close;
	}

	/* Verify CLEAR did not reset statistics */
	if (ioctl(fd, MINI_IOCTL_GET_STATS, &cur_stats) < 0) {
		perror("ioctl MINI_IOCTL_GET_STATS (after clear)");
		report_fail("stats preserved across MINI_IOCTL_CLEAR", strerror(errno));
	} else if (cur_stats.total_reads != base_stats.total_reads ||
		   cur_stats.total_writes != base_stats.total_writes ||
		   cur_stats.bytes_read != base_stats.bytes_read ||
		   cur_stats.bytes_written != base_stats.bytes_written) {
		report_fail("stats preserved across MINI_IOCTL_CLEAR",
			    "statistics changed after MINI_IOCTL_CLEAR");
	} else {
		report_pass("stats preserved across MINI_IOCTL_CLEAR");
	}

	/* 2. Retrieve buffer capacity */
	if (ioctl(fd, MINI_IOCTL_GET_CAPACITY, &capacity) < 0) {
		perror("ioctl MINI_IOCTL_GET_CAPACITY");
		report_fail("MINI_IOCTL_GET_CAPACITY", strerror(errno));
		goto out_close;
	}
	if (capacity == 0) {
		report_fail("MINI_IOCTL_GET_CAPACITY", "capacity reported as 0");
		goto out_close;
	}
	printf("       Reported device capacity: %u bytes\n", capacity);
	report_pass("MINI_IOCTL_GET_CAPACITY");

	/* 3. Write data and verify returned byte count */
	n = write(fd, test_msg, msg_len);
	if (n < 0) {
		perror("write");
		report_fail("write message", strerror(errno));
		goto out_close;
	}
	if (n > 0) {
		expected_writes++;
		expected_bytes_written += (size_t)n;
	}
	if ((size_t)n != msg_len)
		report_fail("write message", "returned byte count mismatch");
	else
		report_pass("write message");

	/* 4. Retrieve buffer size via MINI_IOCTL_GET_SIZE */
	if (ioctl(fd, MINI_IOCTL_GET_SIZE, &size) < 0) {
		perror("ioctl MINI_IOCTL_GET_SIZE");
		report_fail("MINI_IOCTL_GET_SIZE", strerror(errno));
	} else if (size != msg_len) {
		report_fail("MINI_IOCTL_GET_SIZE", "size does not match written bytes");
	} else {
		report_pass("MINI_IOCTL_GET_SIZE");
	}

	/* 5. Seek to start and read back written data */
	pos = lseek(fd, 0, SEEK_SET);
	if (pos < 0) {
		perror("lseek SEEK_SET 0");
		report_fail("lseek(0, SEEK_SET)", strerror(errno));
	} else if (pos != 0) {
		report_fail("lseek(0, SEEK_SET)", "unexpected file position");
	} else {
		memset(read_buf, 0, sizeof(read_buf));
		n = read(fd, read_buf, sizeof(read_buf) - 1);
		if (n < 0) {
			perror("read");
			report_fail("read written message", strerror(errno));
		} else {
			if (n > 0) {
				expected_reads++;
				expected_bytes_read += (size_t)n;
			}
			if ((size_t)n != msg_len ||
			    memcmp(read_buf, test_msg, msg_len) != 0)
				report_fail("read written message",
					    "read data does not match written data");
			else
				report_pass("read written message");
		}
	}

	/* 6. Test lseek with SEEK_SET, SEEK_CUR, and SEEK_END */
	pos = lseek(fd, 7, SEEK_SET); /* "Smart" starts at index 7 */
	if (pos < 0) {
		perror("lseek SEEK_SET 7");
		report_fail("lseek SEEK_SET", strerror(errno));
	} else if (pos != 7) {
		report_fail("lseek SEEK_SET", "unexpected file position");
	} else {
		memset(read_buf, 0, sizeof(read_buf));
		n = read(fd, read_buf, 5);
		if (n == 5 && memcmp(read_buf, "Smart", 5) == 0) {
			expected_reads++;
			expected_bytes_read += 5;
			report_pass("lseek SEEK_SET + partial read");
		} else {
			if (n < 0)
				perror("read after SEEK_SET");
			else if (n > 0) {
				expected_reads++;
				expected_bytes_read += (size_t)n;
			}
			report_fail("lseek SEEK_SET + partial read",
				    "unexpected data or byte count");
		}
	}

	pos = lseek(fd, 1, SEEK_CUR); /* Skip space -> "Virtual" at index 13 */
	if (pos < 0) {
		perror("lseek SEEK_CUR 1");
		report_fail("lseek SEEK_CUR", strerror(errno));
	} else if (pos != 13) {
		report_fail("lseek SEEK_CUR", "unexpected file position");
	} else {
		memset(read_buf, 0, sizeof(read_buf));
		n = read(fd, read_buf, 7);
		if (n == 7 && memcmp(read_buf, "Virtual", 7) == 0) {
			expected_reads++;
			expected_bytes_read += 7;
			report_pass("lseek SEEK_CUR + partial read");
		} else {
			if (n < 0)
				perror("read after SEEK_CUR");
			else if (n > 0) {
				expected_reads++;
				expected_bytes_read += (size_t)n;
			}
			report_fail("lseek SEEK_CUR + partial read",
				    "unexpected data or byte count");
		}
	}

	pos = lseek(fd, -7, SEEK_END); /* Last 7 bytes: "Device!" */
	if (pos < 0) {
		perror("lseek SEEK_END -7");
		report_fail("lseek SEEK_END", strerror(errno));
	} else if (pos != (off_t)(msg_len - 7)) {
		report_fail("lseek SEEK_END", "unexpected file position");
	} else {
		memset(read_buf, 0, sizeof(read_buf));
		n = read(fd, read_buf, 7);
		if (n == 7 && memcmp(read_buf, "Device!", 7) == 0) {
			expected_reads++;
			expected_bytes_read += 7;
			report_pass("lseek SEEK_END + partial read");
		} else {
			if (n < 0)
				perror("read after SEEK_END");
			else if (n > 0) {
				expected_reads++;
				expected_bytes_read += (size_t)n;
			}
			report_fail("lseek SEEK_END + partial read",
				    "unexpected data or byte count");
		}
	}

	/* 7. Gap writes: write "AB" at 0, seek to 6, write "CD", verify 0s in [2..5] */
	if (ioctl(fd, MINI_IOCTL_CLEAR) < 0) {
		perror("ioctl MINI_IOCTL_CLEAR (before gap test)");
		report_fail("gap write setup", strerror(errno));
	} else {
		const char expected_gap[8] = { 'A', 'B', 0, 0, 0, 0, 'C', 'D' };
		int ok = 1;

		n = write(fd, "AB", 2);
		if (n > 0) {
			expected_writes++;
			expected_bytes_written += (size_t)n;
		}
		if (n != 2) {
			if (n < 0)
				perror("write AB");
			ok = 0;
		}

		if (ok) {
			pos = lseek(fd, 6, SEEK_SET);
			if (pos < 0) {
				perror("lseek 6");
				ok = 0;
			} else if (pos != 6) {
				fprintf(stderr,
					"lseek(6, SEEK_SET) returned unexpected position %lld\n",
					(long long)pos);
				ok = 0;
			}
		}

		if (ok) {
			n = write(fd, "CD", 2);
			if (n > 0) {
				expected_writes++;
				expected_bytes_written += (size_t)n;
			}
			if (n != 2) {
				if (n < 0)
					perror("write CD");
				ok = 0;
			}
		}

		if (ok) {
			pos = lseek(fd, 0, SEEK_SET);
			if (pos < 0) {
				perror("lseek 0 (gap read)");
				ok = 0;
			} else if (pos != 0) {
				fprintf(stderr,
					"lseek(0, SEEK_SET) returned unexpected position %lld\n",
					(long long)pos);
				ok = 0;
			}
		}

		if (ok) {
			memset(read_buf, 0xAA, 8);
			n = read(fd, read_buf, 8);
			if (n != 8 || memcmp(read_buf, expected_gap, 8) != 0) {
				if (n < 0)
					perror("read gap");
				else if (n > 0) {
					expected_reads++;
					expected_bytes_read += (size_t)n;
				}
				ok = 0;
			} else {
				expected_reads++;
				expected_bytes_read += 8;
			}
		}

		if (ok)
			report_pass("gap write zero-fill verification");
		else
			report_fail("gap write zero-fill verification",
				    "gap bytes were not zeroed or I/O failed");
	}

	/* 8. Clear buffer with MINI_IOCTL_CLEAR and verify size == 0 and EOF */
	if (ioctl(fd, MINI_IOCTL_CLEAR) < 0) {
		perror("ioctl MINI_IOCTL_CLEAR");
		report_fail("MINI_IOCTL_CLEAR", strerror(errno));
	} else if (ioctl(fd, MINI_IOCTL_GET_SIZE, &size) < 0) {
		perror("ioctl MINI_IOCTL_GET_SIZE (after clear)");
		report_fail("MINI_IOCTL_CLEAR", strerror(errno));
	} else if (size != 0) {
		report_fail("MINI_IOCTL_CLEAR", "buffer size is not 0 after clear");
	} else {
		n = read(fd, read_buf, sizeof(read_buf));
		if (n == 0)
			report_pass("MINI_IOCTL_CLEAR (size=0 and EOF)");
		else
			report_fail("MINI_IOCTL_CLEAR", "read after clear did not return EOF");
	}

	/* 9. Invalid seek positions and unsupported IOCTL command */
	if (lseek(fd, -1, SEEK_SET) == -1 && errno == EINVAL)
		report_pass("invalid lseek (negative offset -> EINVAL)");
	else
		report_fail("invalid lseek (negative offset -> EINVAL)",
			    "expected -1 with errno=EINVAL");

	if (lseek(fd, (off_t)capacity + 1, SEEK_SET) == -1 && errno == EINVAL)
		report_pass("invalid lseek (beyond capacity -> EINVAL)");
	else
		report_fail("invalid lseek (beyond capacity -> EINVAL)",
			    "expected -1 with errno=EINVAL");

	if (lseek(fd, 0, 999) == -1 && errno == EINVAL)
		report_pass("invalid lseek (bad whence -> EINVAL)");
	else
		report_fail("invalid lseek (bad whence -> EINVAL)",
			    "expected -1 with errno=EINVAL");

	if (ioctl(fd, _IO(MINI_IOCTL_MAGIC, 255)) == -1 && errno == ENOTTY)
		report_pass("unsupported IOCTL command (-> ENOTTY)");
	else
		report_fail("unsupported IOCTL command (-> ENOTTY)",
			    "expected -1 with errno=ENOTTY");

	/* 10. Verify usage statistics deltas via MINI_IOCTL_GET_STATS */
	if (ioctl(fd, MINI_IOCTL_GET_STATS, &cur_stats) < 0) {
		perror("ioctl MINI_IOCTL_GET_STATS (final)");
		report_fail("final MINI_IOCTL_GET_STATS", strerror(errno));
	} else {
		__u64 d_reads = cur_stats.total_reads - base_stats.total_reads;
		__u64 d_writes = cur_stats.total_writes - base_stats.total_writes;
		__u64 d_bytes_r = cur_stats.bytes_read - base_stats.bytes_read;
		__u64 d_bytes_w = cur_stats.bytes_written - base_stats.bytes_written;

		printf("       Stats delta: reads=%llu, writes=%llu, bytes_read=%llu, bytes_written=%llu\n",
		       (unsigned long long)d_reads,
		       (unsigned long long)d_writes,
		       (unsigned long long)d_bytes_r,
		       (unsigned long long)d_bytes_w);

		if (d_reads == expected_reads &&
		    d_writes == expected_writes &&
		    d_bytes_r == expected_bytes_read &&
		    d_bytes_w == expected_bytes_written) {
			report_pass("MINI_IOCTL_GET_STATS delta verification");
		} else {
			report_fail("MINI_IOCTL_GET_STATS delta verification",
				    "recorded stats delta does not match expected I/O");
		}
	}

out_close:
	if (close(fd) < 0)
		perror("close " DEVICE_PATH);

	printf("\n=== Summary: %d passed, %d failed ===\n",
	       tests_passed, tests_failed);

	return tests_failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
