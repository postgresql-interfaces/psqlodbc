/*
 * Refresh the connection's cached column information of a table while
 * statements on other threads parse queries on that table.
 *
 * With Parse=1 every table of a parsed statement refers to the
 * connection's cached column list of that table. The parser reads the
 * list without the connection lock. Describing a result column can find
 * that the cached list lacks the column, because columns were added to
 * the table after the list was read. The driver then reads the list
 * again. It must not free the old list while statements read it. A
 * parser that expands "*" counts the table's columns once for the size
 * of its field array and once more for the loop that fills the array.
 * If the list is replaced between the two counts, the loop writes past
 * the array. So the old list stays with the statements that refer to
 * it, and the new list goes in another cache entry.
 *
 * A race cannot be shown deterministically. This stress test checks
 * that the calls work while they contend, that a statement parsed before
 * the refresh keeps its columns, and that a statement parsed after the
 * refresh sees the new columns. A driver that refreshes the list in
 * place passes the test too, unless the write past the array is trapped
 * (by a sanitizer).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#ifdef WIN32
typedef HANDLE thread_t;
#define THREAD_FUNC DWORD WINAPI
typedef DWORD (WINAPI *thread_func_t)(void *);
#define THREAD_RETURN return 0
#else
#include <pthread.h>
typedef pthread_t thread_t;
#define THREAD_FUNC void *
typedef void *(*thread_func_t)(void *);
#define THREAD_RETURN return NULL
#endif

#define ROUNDS			20
#define PARSERS			4
#define PARSES			50

/*
 * The field array of a parsed statement starts with 32 entries and grows
 * by doubling.  WIDE_COLS + 2 columns use 1022 of its 1024 entries.  The
 * 2 spare entries are fewer than the 8 columns that the test adds, so a
 * loop that fills in the added columns writes past the array.
 */
#define WIDE_COLS		1020
#define COLS_BEFORE		(WIDE_COLS + 2)
#define COLS_AFTER		(WIDE_COLS + 10)

#define JOIN_QUERY	"SELECT * FROM colinfo_wide w, colinfo_narrow n"

static HSTMT parser_stmt[PARSERS];
static int parser_errors[PARSERS];
static HSTMT describer_stmt;
static int describer_cols;
static int describer_errors;

static void
start_thread(thread_t *t, thread_func_t func, void *arg)
{
#ifdef WIN32
	*t = CreateThread(NULL, 0, func, arg, 0, NULL);
	if (NULL == *t)
#else
	if (0 != pthread_create(t, NULL, func, arg))
#endif
	{
		printf("could not start a thread\n");
		exit(1);
	}
}

static void
join_thread(thread_t t)
{
#ifdef WIN32
	WaitForSingleObject(t, INFINITE);
	CloseHandle(t);
#else
	pthread_join(t, NULL);
#endif
}

static void
exec_sql(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

static void
create_wide_table(void)
{
	char	   *sql = malloc(64 + WIDE_COLS * 16);
	char	   *p;
	int			i;

	p = sql + sprintf(sql, "CREATE TABLE colinfo_wide (f0 int");
	for (i = 1; i < WIDE_COLS; i++)
		p += sprintf(p, ", f%d int", i);
	strcpy(p, ")");
	exec_sql(sql);
	free(sql);
}

/* the number of result columns the driver's parser finds for JOIN_QUERY */
static int
parse_join(HSTMT hstmt)
{
	SQLRETURN	rc;
	SQLSMALLINT	ncols;

	rc = SQLPrepare(hstmt, (SQLCHAR *) JOIN_QUERY, SQL_NTS);
	if (!SQL_SUCCEEDED(rc))
		return -1;
	rc = SQLNumResultCols(hstmt, &ncols);
	if (!SQL_SUCCEEDED(rc))
		return -1;
	return ncols;
}

/* parse the join over and over, each time it expands the "*" */
static THREAD_FUNC
parser(void *arg)
{
	int			me = *(int *) arg;
	int			i, ncols;

	for (i = 0; i < PARSES; i++)
	{
		ncols = parse_join(parser_stmt[me]);
		/* the column list from before the refresh, or the one after it */
		if (COLS_BEFORE != ncols && COLS_AFTER != ncols)
			parser_errors[me]++;
	}
	THREAD_RETURN;
}

/*
 * The driver's parser does not resolve the derived table, but the server
 * reports the columns as those of colinfo_narrow.  Describing the first
 * one that the cached column list lacks makes the driver read the list
 * again.
 */
static THREAD_FUNC
describer(void *arg)
{
	SQLRETURN	rc;
	SQLSMALLINT	ncols = 0, col;
	SQLSMALLINT	type, nullable;
	SQLULEN		size;
	SQLCHAR		name[64];

	rc = SQLExecDirect(describer_stmt, (SQLCHAR *)
		"SELECT * FROM (SELECT * FROM colinfo_narrow) recent", SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		rc = SQLNumResultCols(describer_stmt, &ncols);
	if (!SQL_SUCCEEDED(rc))
		describer_errors++;
	for (col = 1; col <= ncols; col++)
	{
		rc = SQLDescribeCol(describer_stmt, col, name, sizeof(name), NULL,
							&type, &size, NULL, &nullable);
		if (!SQL_SUCCEEDED(rc))
			describer_errors++;
	}
	describer_cols = ncols;
	THREAD_RETURN;
}

static HSTMT
alloc_stmt(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	return hstmt;
}

static void
free_stmt(HSTMT hstmt)
{
	SQLRETURN	rc;

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);
}

int
main(int argc, char **argv)
{
	thread_t	parser_thread[PARSERS], describer_thread;
	int			parser_no[PARSERS];
	HSTMT		before, after;
	SQLSMALLINT	ncols;
	int			round, i;
	int			bad_before = 0, bad_kept = 0, bad_after = 0;
	int			bad_described = 0;
	int			errors;

	test_connect_ext("Parse=1");

	exec_sql("DROP TABLE IF EXISTS colinfo_wide");
	create_wide_table();

	for (round = 0; round < ROUNDS; round++)
	{
		/* the command tag "DROP TABLE" makes the connection drop its cache */
		exec_sql("DROP TABLE IF EXISTS colinfo_narrow");
		exec_sql("CREATE TABLE colinfo_narrow (id int, amount int)");

		/* the cache holds both tables, and this statement refers to them */
		before = alloc_stmt();
		if (COLS_BEFORE != parse_join(before))
			bad_before++;

		/*
		 * Add columns the way another session would: the command tag is
		 * not "ALTER TABLE", so the connection keeps its column cache.
		 */
		exec_sql("DO $$ BEGIN ALTER TABLE colinfo_narrow"
				 " ADD c1 int, ADD c2 int, ADD c3 int, ADD c4 int,"
				 " ADD c5 int, ADD c6 int, ADD c7 int, ADD c8 int; END $$");

		describer_stmt = alloc_stmt();
		for (i = 0; i < PARSERS; i++)
		{
			parser_no[i] = i;
			parser_stmt[i] = alloc_stmt();
			start_thread(&parser_thread[i], parser, &parser_no[i]);
		}
		start_thread(&describer_thread, describer, NULL);
		for (i = 0; i < PARSERS; i++)
			join_thread(parser_thread[i]);
		join_thread(describer_thread);

		if (10 != describer_cols)
			bad_described++;

		/* a statement parsed after the refresh sees the new columns */
		after = alloc_stmt();
		if (COLS_AFTER != parse_join(after))
			bad_after++;
		/* the one parsed before it keeps the columns it found then */
		ncols = 0;
		if (!SQL_SUCCEEDED(SQLNumResultCols(before, &ncols)) ||
			COLS_BEFORE != ncols)
			bad_kept++;

		free_stmt(after);
		free_stmt(describer_stmt);
		for (i = 0; i < PARSERS; i++)
			free_stmt(parser_stmt[i]);
		/* the last reference to the column list from before the refresh */
		free_stmt(before);
	}

	exec_sql("DROP TABLE colinfo_narrow");
	exec_sql("DROP TABLE colinfo_wide");

	errors = describer_errors;
	for (i = 0; i < PARSERS; i++)
		errors += parser_errors[i];

	printf("%d rounds of %d parsers and a refresh\n", ROUNDS, PARSERS);
	printf("parsed before adding columns: %d wrong column counts\n",
		   bad_before);
	printf("described after adding columns: %d wrong column counts\n",
		   bad_described);
	printf("parsed after the refresh: %d wrong column counts\n", bad_after);
	printf("kept from before the refresh: %d wrong column counts\n", bad_kept);
	printf("calls during the refresh: %d errors\n", errors);

	test_disconnect();

	return 0;
}
