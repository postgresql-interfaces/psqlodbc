/*
 * Test that the debug log does not repeat a long value for every piece of
 * it that SQLGetData() or SQLGetDiagRec() returns.
 *
 * A value that does not fit into the application's buffer is read with one
 * SQLGetData() call for each piece. The driver logs the value when the
 * first piece is read. If it logged all of it again with each of the
 * other pieces, the log would grow with the square of the value's length,
 * and a user who stored a long value could fill the disk the log is on.
 * The driver returns a long diagnostic message in pieces as well, one
 * record for each, and a user who raises a long notice could do the same.
 *
 * The test reads a value of VALUE_LEN x's in pieces, and the diagnostic
 * records of a notice of VALUE_LEN y's, with Debug=1. It then counts in
 * its own log the runs of at least VALUE_LEN x's and of y's, each of
 * which is the whole value or the whole notice.
 *
 * The log file is found in the default log directory, /tmp, by the user
 * name and process ID in its name. On Windows the default directory and
 * the name differ, so the test is skipped there.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#ifndef WIN32
#include <dirent.h>
#include <pwd.h>
#include <unistd.h>
#endif

#define VALUE_LEN	20000
#define PIECE_LEN	100

#ifndef WIN32
/*
 * Count the runs of at least VALUE_LEN x's, in *nvalues, and of y's, in
 * *nnotices, in the debug logs of this process. Return -1 when it does
 * not find a log.
 */
static int
count_whole_values_in_own_logs(int *nvalues, int *nnotices)
{
	char		suffix[256];
	struct passwd *pw = getpwuid(getuid());
	DIR		   *dir;
	struct dirent *ent;
	int			nfiles = 0;

	snprintf(suffix, sizeof(suffix), "%s%u.log",
			 pw ? pw->pw_name : "", (unsigned) getpid());
	if (NULL == (dir = opendir("/tmp")))
		return -1;
	while (NULL != (ent = readdir(dir)))
	{
		size_t		nlen = strlen(ent->d_name);
		size_t		slen = strlen(suffix);
		char		path[1024];
		FILE	   *f;
		char		buf[4096];
		size_t		n, i;
		long		xrun = 0, yrun = 0;

		if (strncmp(ent->d_name, "mylog_", 6) != 0 ||
			nlen < slen || strcmp(ent->d_name + nlen - slen, suffix) != 0)
			continue;
		snprintf(path, sizeof(path), "/tmp/%s", ent->d_name);
		if (NULL == (f = fopen(path, "r")))
			continue;
		nfiles++;
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		{
			for (i = 0; i < n; i++)
			{
				if ('x' != buf[i])
					xrun = 0;
				else if (++xrun == VALUE_LEN)
					(*nvalues)++;
				if ('y' != buf[i])
					yrun = 0;
				else if (++yrun == VALUE_LEN)
					(*nnotices)++;
			}
		}
		fclose(f);
		/* the file is this test's own */
		unlink(path);
	}
	closedir(dir);
	return nfiles > 0 ? 0 : -1;
}
#endif

int
main(int argc, char **argv)
{
#ifdef WIN32
	printf("Skipped, the test reads the log from /tmp\n");
	return 0;
#else
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		sql[100];
	char		buf[PIECE_LEN + 1];
	SQLLEN		ind;
	long		total = 0;
	int			ncalls = 0;
	int			nrecords = 0;
	int			nvalues = 0, nnotices = 0;
	SQLCHAR		sqlstate[6];
	SQLINTEGER	nativeerror;
	SQLSMALLINT	textlen;

	test_connect_ext("Debug=1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	snprintf(sql, sizeof(sql), "SELECT repeat('x', %d)", VALUE_LEN);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);

	/* read the value in pieces of PIECE_LEN bytes */
	for (;;)
	{
		rc = SQLGetData(hstmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind);
		if (SQL_NO_DATA == rc)
			break;
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
		ncalls++;
		total += strlen(buf);
	}
	printf("read %ld bytes with %d SQLGetData calls\n", total, ncalls);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* read the diagnostic records of a long notice */
	snprintf(sql, sizeof(sql),
			 "DO $$BEGIN RAISE NOTICE '%%', repeat('y', %d); END$$",
			 VALUE_LEN);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	while (SQL_SUCCEEDED(SQLGetDiagRec(SQL_HANDLE_STMT, hstmt,
									   (SQLSMALLINT) (nrecords + 1),
									   sqlstate, &nativeerror,
									   (SQLCHAR *) buf, sizeof(buf),
									   &textlen)))
		nrecords++;
	printf("the notice has %s diagnostic record\n",
		   nrecords > 1 ? "more than one" : "one");

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* the driver flushes the log after every line, so the file is complete */
	test_disconnect();

	if (count_whole_values_in_own_logs(&nvalues, &nnotices) < 0)
	{
		printf("the log of this process was not found in /tmp\n");
		return 1;
	}
	printf("found the log\n");
	printf("the whole value is logged for every piece: %s\n",
		   nvalues >= ncalls ? "YES" : "no");
	printf("the whole notice is logged for every record: %s\n",
		   nnotices >= nrecords ? "YES" : "no");
	return 0;
#endif
}
