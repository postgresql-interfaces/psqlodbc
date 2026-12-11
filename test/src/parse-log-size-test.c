/*
 * Test that the driver's debug log grows in proportion to the length of a
 * statement that the driver parses itself (Parse=1), and not with the
 * square of that length.
 *
 * The parser logs a line for each token, and a line for each "*" it
 * expands. A line that holds the rest of the statement, or a line for
 * each field moved past an expanded "*", makes the log of one parse grow
 * with the square of the statement length. With such lines, preparing a
 * statement of 1000 stars over a one-column table and counting its result
 * columns writes 40 MB of log.
 *
 * The test turns the log on with Debug=1 on its first connection and
 * measures how much the log grows while one statement is prepared and
 * its result columns are counted. It does that for a statement and for
 * one with twice as many tokens, and prints whether the second growth is
 * less than three times the first. Growth in proportion to the length
 * gives two times; growth with its square gives four.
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
#include <dirent.h>
#include <pwd.h>
#include <unistd.h>
#include <sys/stat.h>

/* the values of the IN list, and the stars, of the smaller statements */
#define NVALUES	1000
#define NSTARS	500

/*
 * Return the total size of this process's log files. When 'remove' is
 * set, delete them as well.
 */
static long
own_log_size(int remove)
{
	char		suffix[256];
	struct passwd *pw = getpwuid(getuid());
	DIR		   *dir;
	struct dirent *ent;
	long		total = 0;

	snprintf(suffix, sizeof(suffix), "%s%u.log",
			 pw ? pw->pw_name : "", (unsigned) getpid());
	if (NULL == (dir = opendir("/tmp")))
		return 0;
	while (NULL != (ent = readdir(dir)))
	{
		size_t		nlen = strlen(ent->d_name);
		size_t		slen = strlen(suffix);
		char		path[1024];
		struct stat st;

		if (strncmp(ent->d_name, "mylog_", 6) != 0 ||
			nlen < slen || strcmp(ent->d_name + nlen - slen, suffix) != 0)
			continue;
		snprintf(path, sizeof(path), "/tmp/%s", ent->d_name);
		if (0 == stat(path, &st))
			total += (long) st.st_size;
		/* the files are this test's own */
		if (remove)
			unlink(path);
	}
	closedir(dir);
	return total;
}

/*
 * Prepare 'sql', count its result columns, and return how many bytes
 * that added to the log.
 */
static long
log_growth(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLSMALLINT	colcount;
	long		start;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	start = own_log_size(0);
	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLNumResultCols(hstmt, &colcount);
	CHECK_STMT_RESULT(rc, "SQLNumResultCols failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
	return own_log_size(0) - start;
}

/* SELECT c FROM parse_log_tab WHERE c IN (0,0,...,0) */
static char *
in_list_query(int nvalues)
{
	char	   *sql = malloc(64 + 2 * nvalues);
	char	   *p;
	int			i;

	p = sql + sprintf(sql, "SELECT c FROM parse_log_tab WHERE c IN (0");
	for (i = 1; i < nvalues; i++)
		p += sprintf(p, ",0");
	strcpy(p, ")");
	return sql;
}

/* SELECT *,*,...,* FROM parse_log_tab */
static char *
stars_query(int nstars)
{
	char	   *sql = malloc(64 + 2 * nstars);
	char	   *p;
	int			i;

	p = sql + sprintf(sql, "SELECT *");
	for (i = 1; i < nstars; i++)
		p += sprintf(p, ",*");
	strcpy(p, " FROM parse_log_tab");
	return sql;
}

static void
compare(const char *label, char *(*build)(int), int n)
{
	char	   *sql;
	long		small, large;

	sql = build(n);
	small = log_growth(sql);
	free(sql);
	sql = build(2 * n);
	large = log_growth(sql);
	free(sql);
	if (small <= 0)
		printf("%s: the log did not grow\n", label);
	else if (large < 3 * small)
		printf("%s: twice as long, log grows less than 3 times\n", label);
	else
		printf("%s: twice as long, log grows 3 times or more "
			   "(%ld and %ld bytes)\n", label, small, large);
}
#endif

int
main(int argc, char **argv)
{
#ifdef WIN32
	printf("Skipped, the test reads the logs from /tmp\n");
	return 0;
#else
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect_ext("Debug=1;Parse=1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "CREATE TEMPORARY TABLE parse_log_tab (c int)",
					   SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	/* the first parse over the table also reads its columns */
	log_growth("SELECT * FROM parse_log_tab");

	compare("IN list", in_list_query, NVALUES);
	compare("stars", stars_query, NSTARS);

	test_disconnect();
	own_log_size(1);

	return 0;
#endif
}
