/*
 * Test that the driver does not create its debug and communication logs
 * while the effective user of the process differs from the real one.
 *
 * The logs stay open for the whole process. Take a service that uses
 * seteuid() to act as each of its clients in turn. If the driver created
 * the logs while the service acts as one client, that client would own
 * the files and could read what the driver logs for the other clients.
 *
 * The test runs as root. It turns both logs on in a connection made with
 * the effective user set to "nobody", and then in a connection made as
 * root, and after each it reports who owns the log files of this process.
 * The first connection may fail, because the server does not know
 * "nobody"; the driver opens its logs before it connects. A connection
 * without logging stays open all the time, so that the driver stays
 * loaded.
 *
 * Only root can switch the effective user, so the test is skipped for
 * other users. The log files are found in the default log directory,
 * /tmp, by the user name and process ID in their names. On Windows the
 * logs are elsewhere and the test is skipped too.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#ifndef WIN32
#include <dirent.h>
#include <pwd.h>
#include <unistd.h>
#include <sys/stat.h>
#endif

#define SKIPPED "Skipped, the test needs root, the user nobody and /tmp"

#ifndef WIN32
/*
 * Find the log file of this process whose name starts with prefix.
 * Return 1 and its path in path when there is one.
 */
static int
find_log(const char *prefix, char *path, size_t pathlen)
{
	char		suffix[256];
	struct passwd *pw = getpwuid(getuid());
	DIR		   *dir;
	struct dirent *ent;
	int			found = 0;

	snprintf(suffix, sizeof(suffix), "%s%u.log",
			 pw ? pw->pw_name : "", (unsigned) getpid());
	if (NULL == (dir = opendir("/tmp")))
		return 0;
	while (!found && NULL != (ent = readdir(dir)))
	{
		size_t		nlen = strlen(ent->d_name);
		size_t		slen = strlen(suffix);

		if (strncmp(ent->d_name, prefix, strlen(prefix)) != 0 ||
			nlen < slen || strcmp(ent->d_name + nlen - slen, suffix) != 0)
			continue;
		snprintf(path, pathlen, "/tmp/%s", ent->d_name);
		found = 1;
	}
	closedir(dir);
	return found;
}

static void
report_log(const char *what, const char *prefix, uid_t other)
{
	char		path[1024];
	struct stat st;

	if (!find_log(prefix, path, sizeof(path)) || stat(path, &st) != 0)
		printf("%s: not created\n", what);
	else if (st.st_uid == getuid())
		printf("%s: owned by the user the process runs as\n", what);
	else if (st.st_uid == other)
		printf("%s: owned by the effective user nobody\n", what);
	else
		printf("%s: owned by uid %u\n", what, (unsigned) st.st_uid);
}

static void
remove_log(const char *prefix)
{
	char		path[1024];

	while (find_log(prefix, path, sizeof(path)))
	{
		if (unlink(path) != 0)
			break;
	}
}

/* Connect with both logs on, and disconnect if the connection is made. */
static void
connect_logged(SQLHENV henv)
{
	SQLHDBC		hdbc = SQL_NULL_HDBC;
	SQLRETURN	rc;
	char		connstr[512];

	snprintf(connstr, sizeof(connstr), "DSN=%s;Debug=1;CommLog=1",
			 get_test_dsn());
	rc = SQLAllocHandle(SQL_HANDLE_DBC, henv, &hdbc);
	CHECK_CONN_RESULT(rc, "failed to allocate connection handle", hdbc);
	rc = SQLDriverConnect(hdbc, NULL, (SQLCHAR *) connstr, SQL_NTS,
						  NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	if (SQL_SUCCEEDED(rc))
		SQLDisconnect(hdbc);
	SQLFreeHandle(SQL_HANDLE_DBC, hdbc);
}
#endif

int
main(int argc, char **argv)
{
#ifdef WIN32
	printf("%s\n", SKIPPED);
	return 0;
#else
	struct passwd *nobody = getpwnam("nobody");
	uid_t		nobody_uid;

	if (geteuid() != 0 || getuid() != 0 || NULL == nobody ||
		0 == nobody->pw_uid)
	{
		printf("%s\n", SKIPPED);
		return 0;
	}
	nobody_uid = nobody->pw_uid;

	/* keeps the driver loaded, and turns neither log on */
	test_connect();

	if (seteuid(nobody_uid) != 0)
	{
		printf("seteuid(nobody) failed\n");
		return 1;
	}
	connect_logged(env);
	if (seteuid(0) != 0)
	{
		printf("seteuid(0) failed\n");
		return 1;
	}
	printf("after a connection with the effective user nobody:\n");
	report_log("debug log", "mylog_", nobody_uid);
	report_log("communication log", "psqlodbc_", nobody_uid);

	connect_logged(env);
	printf("after a connection as root:\n");
	report_log("debug log", "mylog_", nobody_uid);
	report_log("communication log", "psqlodbc_", nobody_uid);

	test_disconnect();
	remove_log("mylog_");
	remove_log("psqlodbc_");
	return 0;
#endif
}
