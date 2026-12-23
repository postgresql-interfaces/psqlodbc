/*
 * Test large objects written and read by two threads, each through a
 * statement of its own, on one connection.
 *
 * In autocommit mode the driver begins a transaction of its own for a
 * large object. It opens the object, writes or reads it and closes it
 * again, each in a round trip of its own. The statement commits when it
 * is finished. The transaction and the large object descriptor belong to
 * the connection. When the other thread commits between two of these
 * round trips, the server closes the descriptor. The server gives the
 * number of that descriptor to the large object that the other thread
 * opens next. The data must not be written into, or read from, that
 * large object.
 *
 * A race cannot be shown deterministically: this is a stress test that
 * checks that every call succeeds and every document has its own bytes.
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

#define NTHREADS	2
#define DOC_LEN		100
#define UPLOADS		300		/* per thread */
#define DOCS		50		/* to read, per thread */
#define READ_ROUNDS	8

typedef struct
{
	int		id;				/* the thread's documents consist of 'A' + id */
	HSTMT	hstmt;
	int		done;			/* documents written or read */
	int		foreign;		/* documents read that have other bytes */
} Worker;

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

/* store documents, each with one SQLPutData call */
static THREAD_FUNC
writer(void *arg)
{
	Worker	   *w = (Worker *) arg;
	SQLINTEGER	owner = w->id;
	SQLLEN		cbOwner = 0, cbDoc = SQL_DATA_AT_EXEC;
	SQLPOINTER	paramid;
	char		doc[DOC_LEN];
	int			i;

	memset(doc, 'A' + w->id, sizeof(doc));
	/*
	 * The statement starts with a comment, not with INSERT INTO. For a
	 * statement that starts with INSERT INTO, SQLParamData records the
	 * table in the connection, see SC_setInsertedTable(). The other thread
	 * changes that record at the same time. This test is about the large
	 * objects only.
	 */
	SQLPrepare(w->hstmt,
			   (SQLCHAR *) "/* upload */ INSERT INTO lo_threads_tab "
			   "VALUES (?, ?)", SQL_NTS);
	SQLBindParameter(w->hstmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER,
					 0, 0, &owner, 0, &cbOwner);
	SQLBindParameter(w->hstmt, 2, SQL_PARAM_INPUT, SQL_C_BINARY,
					 SQL_LONGVARBINARY, 0, 0, (SQLPOINTER) 2, 0, &cbDoc);
	for (i = 0; i < UPLOADS; i++)
	{
		if (SQL_NEED_DATA == SQLExecute(w->hstmt) &&
			SQL_NEED_DATA == SQLParamData(w->hstmt, &paramid) &&
			SQL_SUCCEEDED(SQLPutData(w->hstmt, doc, sizeof(doc))) &&
			SQL_SUCCEEDED(SQLParamData(w->hstmt, &paramid)))
			w->done++;
		else
			SQLCancel(w->hstmt);
		SQLFreeStmt(w->hstmt, SQL_CLOSE);
	}
	THREAD_RETURN;
}

/* read the thread's own documents with SQLGetData */
static THREAD_FUNC
reader(void *arg)
{
	Worker	   *w = (Worker *) arg;
	char		sql[100];
	char		doc[2 * DOC_LEN];
	SQLLEN		ind, k;
	int			i;

	snprintf(sql, sizeof(sql),
			 "SELECT large_data FROM lo_threads_tab WHERE owner = %d", w->id);
	for (i = 0; i < READ_ROUNDS; i++)
	{
		if (SQL_SUCCEEDED(SQLExecDirect(w->hstmt, (SQLCHAR *) sql, SQL_NTS)))
		{
			while (SQL_SUCCEEDED(SQLFetch(w->hstmt)))
			{
				if (!SQL_SUCCEEDED(SQLGetData(w->hstmt, 1, SQL_C_BINARY,
											  doc, sizeof(doc), &ind)))
					continue;
				w->done++;
				for (k = 0; k < ind && k < (SQLLEN) sizeof(doc); k++)
				{
					if (doc[k] != 'A' + w->id)
					{
						w->foreign++;
						break;
					}
				}
			}
		}
		SQLFreeStmt(w->hstmt, SQL_CLOSE);
	}
	THREAD_RETURN;
}

static void
run_threads(Worker *workers, thread_func_t func)
{
	thread_t	threads[NTHREADS];
	int			i;

	for (i = 0; i < NTHREADS; i++)
	{
		workers[i].done = workers[i].foreign = 0;
		start_thread(&threads[i], func, &workers[i]);
	}
	for (i = 0; i < NTHREADS; i++)
		join_thread(threads[i]);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	Worker		workers[NTHREADS];
	char		sql[500];
	int			i, done, foreign;

	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	for (i = 0; i < NTHREADS; i++)
	{
		workers[i].id = i;
		rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &workers[i].hstmt);
		CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	}

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
					   "CREATE TEMPORARY TABLE lo_threads_tab "
					   "(owner int4, large_data lo)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	/**** Write large objects ****/
	printf("writing\n");
	run_threads(workers, writer);
	for (i = done = 0; i < NTHREADS; i++)
		done += workers[i].done;
	printf("%d of %d documents written\n", done, NTHREADS * UPLOADS);

	/*
	 * A failed upload can leave a transaction open, or a row whose oid
	 * names a large object that does not exist.
	 */
	SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT count(*) FROM"
		" (SELECT owner, CASE WHEN EXISTS"
		"  (SELECT 1 FROM pg_largeobject_metadata m"
		"   WHERE m.oid = large_data::oid)"
		" THEN encode(lo_get(large_data::oid), 'escape') END AS content"
		" FROM lo_threads_tab) AS stored"
		" WHERE replace(content, chr(65 + owner), '') <> ''", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	printf("documents that hold bytes of the other thread\n");
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/**** Read large objects ****/
	printf("reading\n");
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "TRUNCATE lo_threads_tab", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	snprintf(sql, sizeof(sql),
			 "INSERT INTO lo_threads_tab"
			 " SELECT o,"
			 " lo_from_bytea(0, decode(repeat(to_hex(65 + o), %d), 'hex'))"
			 " FROM generate_series(0, %d) o, generate_series(1, %d)",
			 DOC_LEN, NTHREADS - 1, DOCS);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	run_threads(workers, reader);
	for (i = done = foreign = 0; i < NTHREADS; i++)
	{
		done += workers[i].done;
		foreign += workers[i].foreign;
	}
	printf("%d of %d documents read\n", done, NTHREADS * DOCS * READ_ROUNDS);
	printf("%d documents read with bytes of the other thread\n", foreign);

	for (i = 0; i < NTHREADS; i++)
		SQLFreeHandle(SQL_HANDLE_STMT, workers[i].hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();

	return 0;
}
