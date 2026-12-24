/*
 * Test that the driver's debug and communication logs don't tell how long
 * a password is.
 *
 * The logs show every password as xxxxx. A line that gives the length of
 * a string with the password in it tells the length of the password all
 * the same. Such strings are the password argument of SQLConnect, the
 * connection string, and the completed connection string that
 * SQLDriverConnect returns. So the test connects with a short password
 * and with a long one, in each of the ways an application can, and
 * compares what the driver logged for the two. A line that both logs
 * have, but with another number in it, tells the length. The logs of two
 * passwords of the same length are compared first. That shows that the
 * numbers do not change from one connect to the next for another reason.
 *
 * A first connection turns both logs on, with Debug=3 so that the detail
 * lines are logged as well, and stays open, so that the connections
 * after it are logged from the start. Their connects may fail where the
 * server checks the password; the driver logs the strings before it
 * finds that out.
 *
 * The log files are found in the default log directory, /tmp, by the user
 * name and process ID in their names. On Windows the default directory
 * and the names differ, so the test is skipped there.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#ifndef WIN32
#include <ctype.h>
#include <dirent.h>
#include <pwd.h>
#include <unistd.h>
#endif

/* Letters and digits only, which a connection string holds as they are */
#define SHORT_PASSWORD "Sx1aaaa"
#define OTHER_SHORT_PASSWORD "Sx2bbbb"
#define LONG_PASSWORD "Sx3ccccSx3ddddSx3eeeeSx3ffff"

#ifndef WIN32
enum
{
	BY_CONNECT,
	BY_DRIVERCONNECT,
	BY_CONNECTW,
	BY_DRIVERCONNECTW,
	NWAYS
};
static const char *const ways[NWAYS] = {
	"SQLConnect", "SQLDriverConnect", "SQLConnectW", "SQLDriverConnectW"
};

/* MyLog and CommLog */
#define NLOGS 2
static const char *const log_prefixes[NLOGS] = {"mylog_", "psqlodbc_"};
static char log_paths[NLOGS][1024];

static void
to_wide(const char *s, SQLWCHAR *w)
{
	while (*s)
		*w++ = (unsigned char) *s++;
	*w = 0;
}

/*
 * Find the log files of this process. Return how many there are.
 */
static int
find_own_logs(void)
{
	char		suffix[256];
	struct passwd *pw = getpwuid(getuid());
	DIR		   *dir;
	struct dirent *ent;
	int			i, nfiles = 0;

	snprintf(suffix, sizeof(suffix), "%s%u.log",
			 pw ? pw->pw_name : "", (unsigned) getpid());
	if (NULL == (dir = opendir("/tmp")))
		return 0;
	while (NULL != (ent = readdir(dir)))
	{
		size_t		nlen = strlen(ent->d_name);
		size_t		slen = strlen(suffix);

		if (nlen < slen || strcmp(ent->d_name + nlen - slen, suffix) != 0)
			continue;
		for (i = 0; i < NLOGS; i++)
		{
			if (strncmp(ent->d_name, log_prefixes[i],
						strlen(log_prefixes[i])) != 0)
				continue;
			snprintf(log_paths[i], sizeof(log_paths[i]), "/tmp/%s",
					 ent->d_name);
			nfiles++;
		}
	}
	closedir(dir);
	return nfiles;
}

static long
log_size(int i)
{
	FILE	   *f = fopen(log_paths[i], "r");
	long		size = 0;

	if (f)
	{
		if (fseek(f, 0, SEEK_END) == 0)
			size = ftell(f);
		fclose(f);
	}
	return size < 0 ? 0 : size;
}

/*
 * Append to *all what log i holds from offset on, without the numbers
 * that differ from one connect to the next with the same password: the
 * thread ID or the time in brackets at the start of a line, and the
 * digits of an address.
 */
static void
append_log(int i, long offset, char **all, size_t *alllen)
{
	long		size = log_size(i);
	FILE	   *f;
	char	   *grown;
	int			c, prev = '\n', prev2 = 0;

	if (size <= offset ||
		NULL == (grown = realloc(*all, *alllen + (size - offset) + 1)))
		return;
	*all = grown;
	grown[*alllen] = '\0';
	if (NULL == (f = fopen(log_paths[i], "r")))
		return;
	if (fseek(f, offset, SEEK_SET) == 0)
	{
		while (offset++ < size && (c = getc(f)) != EOF)
		{
			if ('\n' == prev && '[' == c)
			{
				/* skip to the closing bracket */
				while (offset++ < size && (c = getc(f)) != EOF && ']' != c)
					;
				continue;
			}
			if ('0' == prev2 && 'x' == prev && isxdigit(c))
				continue;
			grown[(*alllen)++] = (char) c;
			grown[*alllen] = '\0';
			prev2 = prev;
			prev = c;
		}
	}
	fclose(f);
}

/*
 * Connect in one of the ways with a password, disconnect, and return what
 * the driver logged meanwhile.
 */
static char *
log_of_connect(int way, const char *password)
{
	SQLRETURN	rc;
	SQLHDBC		conn2 = SQL_NULL_HDBC;
	char		connstr[512];
	SQLCHAR		out[2048];
	SQLWCHAR	wconnstr[512], wdsn[128], wpassword[64], wout[2048];
	SQLSMALLINT	outlen;
	long		offsets[NLOGS];
	char	   *logged = NULL;
	size_t		loggedlen = 0;
	int			i;

	for (i = 0; i < NLOGS; i++)
		offsets[i] = log_size(i);

	snprintf(connstr, sizeof(connstr), "DSN=%s;PWD=%s", get_test_dsn(),
			 password);
	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &conn2);
	CHECK_CONN_RESULT(rc, "failed to allocate connection handle", conn2);
	switch (way)
	{
		case BY_CONNECT:
			rc = SQLConnect(conn2, (SQLCHAR *) get_test_dsn(), SQL_NTS,
							NULL, 0, (SQLCHAR *) password, SQL_NTS);
			break;
		case BY_DRIVERCONNECT:
			rc = SQLDriverConnect(conn2, NULL, (SQLCHAR *) connstr, SQL_NTS,
								  out, sizeof(out), &outlen,
								  SQL_DRIVER_NOPROMPT);
			break;
		case BY_CONNECTW:
			to_wide(get_test_dsn(), wdsn);
			to_wide(password, wpassword);
			rc = SQLConnectW(conn2, wdsn, SQL_NTS, NULL, 0, wpassword,
							 SQL_NTS);
			break;
		case BY_DRIVERCONNECTW:
			to_wide(connstr, wconnstr);
			rc = SQLDriverConnectW(conn2, NULL, wconnstr, SQL_NTS, wout,
								   sizeof(wout) / sizeof(wout[0]), &outlen,
								   SQL_DRIVER_NOPROMPT);
			break;
	}
	if (SQL_SUCCEEDED(rc))
		SQLDisconnect(conn2);
	SQLFreeHandle(SQL_HANDLE_DBC, conn2);

	for (i = 0; i < NLOGS; i++)
		append_log(i, offsets[i], &logged, &loggedlen);
	return logged;
}

/*
 * Whether two lines are the same apart from the numbers in them.
 */
static int
same_but_for_numbers(const char *line1, size_t len1,
					 const char *line2, size_t len2)
{
	size_t		i = 0, j = 0;

	while (i < len1 && j < len2)
	{
		if (isdigit((unsigned char) line1[i]) &&
			isdigit((unsigned char) line2[j]))
		{
			while (i < len1 && isdigit((unsigned char) line1[i]))
				i++;
			while (j < len2 && isdigit((unsigned char) line2[j]))
				j++;
		}
		else if (line1[i++] != line2[j++])
			return 0;
	}
	return i == len1 && j == len2;
}

/*
 * Look for a line of log2 that log1 has only with another number in it.
 * Return it, and log1's line in *line1, or NULL if there is none. A line
 * that only one of the logs has doesn't count: the driver logs some lines
 * or not depending on where the connection happens to be in memory.
 */
static const char *
changed_number(const char *log1, const char *log2, const char **line1)
{
	const char *l1, *l2;
	size_t		len1, len2;

	for (l2 = log2; *l2; l2 += len2 + ('\n' == l2[len2]))
	{
		len2 = strcspn(l2, "\n");
		*line1 = NULL;
		for (l1 = log1; *l1; l1 += len1 + ('\n' == l1[len1]))
		{
			len1 = strcspn(l1, "\n");
			if (len1 == len2 && strncmp(l1, l2, len1) == 0)
				break;
			if (!*line1 && same_but_for_numbers(l1, len1, l2, len2))
				*line1 = l1;
		}
		if (!*l1 && *line1)
			return l2;
	}
	return NULL;
}

static void
print_lines(const char *line1, const char *line2)
{
	printf("< %.*s\n> %.*s\n", (int) strcspn(line1, "\n"), line1,
		   (int) strcspn(line2, "\n"), line2);
}
#endif

int
main(int argc, char **argv)
{
#ifdef WIN32
	printf("Skipped, the test reads the logs from /tmp\n");
	return 0;
#else
	int			way, i;
	const char *line1, *line2;

	test_connect_ext("Debug=3;CommLog=1");

	if (find_own_logs() != NLOGS)
	{
		printf("the logs of this process were not found in /tmp\n");
		return 1;
	}
	printf("found the logs\n");

	for (way = 0; way < NWAYS; way++)
	{
		char	   *logged, *logged_other, *logged_long;

		logged = log_of_connect(way, SHORT_PASSWORD);
		logged_other = log_of_connect(way, OTHER_SHORT_PASSWORD);
		logged_long = log_of_connect(way, LONG_PASSWORD);
		if (!logged || !logged_other || !logged_long)
		{
			printf("%s: the logs are empty\n", ways[way]);
			return 1;
		}
		if (NULL != (line2 = changed_number(logged, logged_other, &line1)))
		{
			printf("%s: the logs of two passwords of the same length differ\n",
				   ways[way]);
			print_lines(line1, line2);
		}
		else if (NULL != (line2 = changed_number(logged_other, logged_long,
												 &line1)))
		{
			printf("%s: the length of the password is IN THE LOGS\n",
				   ways[way]);
			print_lines(line1, line2);
		}
		else
			printf("%s: the length of the password is not in the logs\n",
				   ways[way]);
		free(logged);
		free(logged_other);
		free(logged_long);
	}

	/* closing the first connection closes the logs */
	test_disconnect();

	/* the files are this test's own */
	for (i = 0; i < NLOGS; i++)
		unlink(log_paths[i]);
	return 0;
#endif
}
