/*
 * Test that the driver does not use an existing file that other users can
 * read as its debug log.
 *
 * The name of the log is predictable and its default directory, /tmp, is
 * shared. Another local user who can read a file of this user's, in a
 * directory they can write to, can open that file and rename() it to the
 * name of the log. The other user keeps the descriptor and reads through
 * it what is logged to the file, even after the driver changes the mode
 * of the file.
 *
 * The driver opens its log once per process, and the file has to be there
 * before that, so the test runs itself again twice with execl(), which
 * keeps the process ID and with it the name of the log. The first run
 * connects with Debug=1 and finds the log the driver created. The second
 * run must log to that file again: the driver created it with mode 0600,
 * and a later process with the same ID and name may open it. It then puts
 * a file with mode 0644 in its place, as the rename would, and the third
 * run checks that connecting did not change that file.
 *
 * The log is found in the default log directory, /tmp, by the user name
 * and process ID in its name. On Windows the default directory and the
 * names differ, so the test is skipped there.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#ifndef WIN32
#include <dirent.h>
#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#define NOTES "notes\n"

/*
 * Look in dir for the debug log of this process. Return 1 and its path
 * when there is one.
 */
static int
find_own_log(const char *dir, char *path, size_t pathlen)
{
	char		suffix[256];
	struct passwd *pw = getpwuid(getuid());
	DIR		   *d;
	struct dirent *ent;
	int			found = 0;

	snprintf(suffix, sizeof(suffix), "%s%u.log",
			 pw ? pw->pw_name : "", (unsigned) getpid());
	if (NULL == (d = opendir(dir)))
		return 0;
	while (!found && NULL != (ent = readdir(d)))
	{
		size_t		nlen = strlen(ent->d_name);
		size_t		slen = strlen(suffix);

		if (strncmp(ent->d_name, "mylog_", 6) != 0 ||
			nlen < slen || strcmp(ent->d_name + nlen - slen, suffix) != 0)
			continue;
		snprintf(path, pathlen, "%s/%s", dir, ent->d_name);
		found = 1;
	}
	closedir(d);
	return found;
}

/* Run this program again in the same process, for the driver to open path */
static void
run_again(const char *program, const char *run, const char *path,
		  const char *size)
{
	fflush(stdout);
	execl(program, program, run, path, size, (char *) NULL);
	printf("could not run %s again\n", program);
	exit(1);
}
#endif

int
main(int argc, char **argv)
{
#ifdef WIN32
	printf("Skipped, the test puts its file in /tmp\n");
	return 0;
#else
	char		path[1024], size[32];
	struct stat st;
	struct passwd *pw;
	int			fd;

	test_connect_ext("Debug=1");
	test_disconnect();

	if (argc < 3)
	{
		if (!find_own_log("/tmp", path, sizeof(path)) || stat(path, &st) != 0)
		{
			printf("the log of this process was not found in /tmp\n");
			return 1;
		}
		printf("found the log, its mode is %04o\n",
			   (unsigned) (st.st_mode & 07777));
		snprintf(size, sizeof(size), "%ld", (long) st.st_size);
		run_again(argv[0], "own", path, size);
	}
	if (strcmp(argv[1], "own") == 0 && argc > 3)
	{
		printf("the driver's own log: %s\n",
			   (stat(argv[2], &st) == 0 &&
				(long) st.st_size > atol(argv[3])) ?
			   "used again" : "NOT USED AGAIN");

		/* stands for a file of this user's that another user moved here */
		unlink(argv[2]);
		fd = open(argv[2], O_WRONLY | O_CREAT | O_EXCL, 0644);
		if (fd < 0 ||
			write(fd, NOTES, strlen(NOTES)) != (ssize_t) strlen(NOTES) ||
			fchmod(fd, 0644) != 0 || close(fd) != 0)
		{
			printf("could not create a file at the path of the log\n");
			return 1;
		}
		run_again(argv[0], "moved", argv[2], NULL);
	}
	printf("a file that others can read: %s\n",
		   (stat(argv[2], &st) == 0 && (st.st_mode & 07777) == 0644 &&
			st.st_size == (off_t) strlen(NOTES)) ?
		   "not changed" : "USED AS THE LOG");

	/* the test's own files; the driver wrote its log in the home directory */
	unlink(argv[2]);
	pw = getpwuid(geteuid());
	if (pw && pw->pw_dir && find_own_log(pw->pw_dir, path, sizeof(path)))
		unlink(path);
	return 0;
#endif
}
