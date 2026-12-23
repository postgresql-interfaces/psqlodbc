/*
 * INSERT from many threads at once, each thread with a statement handle
 * of its own on one shared connection.
 *
 * After every INSERT the driver replaces the schema and table name it
 * keeps on the connection for @@identity. Two threads must not both free
 * the old name. A thread that has @@identity resolved at the same time
 * must not read a freed name. A race cannot be shown deterministically.
 * This is a stress test. A driver that changes the names without the
 * connection lock passes it too, unless the double free or the read is
 * trapped (by a sanitizer, or at times by the C library's own check).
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

#define THREADS 8
#define INSERTS_PER_THREAD 3000
#define DESCRIBES 2000

/*
 * Half the threads insert into each table: with one table name for all
 * of them the double free shows far less often. Schema-qualified, so
 * that both of the connection's names are replaced.
 */
static const char *const inserts[] = {
	"INSERT INTO public.insert_threads VALUES (1)",
	"INSERT INTO public.insert_threads_other_table VALUES (1)",
};

struct worker
{
	thread_t	thread;
	HSTMT		hstmt;
	const char *insert;
};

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
exec(HSTMT hstmt, const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, (char *) sql, hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);
}

static THREAD_FUNC
insert_rows(void *arg)
{
	struct worker *w = arg;
	int			i;

	for (i = 0; i < INSERTS_PER_THREAD; i++)
		exec(w->hstmt, w->insert);
	THREAD_RETURN;
}

/*
 * Describing the statement makes the driver replace @@identity, for
 * which it reads the names that the inserting threads replace.
 */
static THREAD_FUNC
describe_identity(void *arg)
{
	struct worker *w = arg;
	SQLSMALLINT	ncols;
	SQLRETURN	rc;
	int			i;

	for (i = 0; i < DESCRIBES; i++)
	{
		rc = SQLPrepare(w->hstmt, (SQLCHAR *) "SELECT @@identity",
						SQL_NTS);
		CHECK_STMT_RESULT(rc, "SQLPrepare failed", w->hstmt);
		rc = SQLNumResultCols(w->hstmt, &ncols);
		CHECK_STMT_RESULT(rc, "SQLNumResultCols failed", w->hstmt);
		if (1 != ncols)
		{
			printf("@@identity was described with %d columns\n", ncols);
			exit(1);
		}
		SQLFreeStmt(w->hstmt, SQL_CLOSE);
	}
	THREAD_RETURN;
}

int
main(int argc, char **argv)
{
	struct worker workers[THREADS + 1];
	HSTMT		hstmt;
	SQLRETURN	rc;
	int			i;

	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/*
	 * UNLOGGED: a commit does not wait for the WAL, so the threads'
	 * INSERTs follow each other closely
	 */
	exec(hstmt, "DROP TABLE IF EXISTS insert_threads, "
		 "insert_threads_other_table");
	exec(hstmt, "CREATE UNLOGGED TABLE insert_threads (i int4)");
	exec(hstmt, "CREATE UNLOGGED TABLE insert_threads_other_table (i int4)");

	for (i = 0; i <= THREADS; i++)
	{
		struct worker *w = &workers[i];

		rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &w->hstmt);
		CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
		w->insert = inserts[i % 2];
	}
	/* the last one describes, the others insert */
	for (i = 0; i < THREADS; i++)
		start_thread(&workers[i].thread, insert_rows, &workers[i]);
	start_thread(&workers[THREADS].thread, describe_identity,
				 &workers[THREADS]);
	for (i = 0; i <= THREADS; i++)
		join_thread(workers[i].thread);
	printf("%d threads inserted %d rows each\n", THREADS,
		   INSERTS_PER_THREAD);

	for (i = 0; i <= THREADS; i++)
		SQLFreeHandle(SQL_HANDLE_STMT, workers[i].hstmt);
	exec(hstmt, "DROP TABLE insert_threads, insert_threads_other_table");
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();

	return 0;
}
