/*
 * Test large objects written and read in pieces by several statements
 * of one connection, the pieces of the statements taking turns.
 *
 * In autocommit mode the driver begins a transaction of its own for a
 * large object, and the statement that finishes first commits it. That
 * closes the large object descriptors of the other statements too, and
 * the server gives their numbers to the large objects opened next. A
 * later piece must go to, or come from, the statement's own large
 * object.
 *
 * When the large object of a later piece is gone, the piece fails. The
 * failed lo_open aborts the driver's transaction, and the driver must end
 * that transaction, or every other statement of the connection fails.
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"

#define NSTMTS	3

static HSTMT	hstmts[NSTMTS];
static SQLLEN	cbParam = SQL_DATA_AT_EXEC;

static void
start_insert(int id)
{
	HSTMT		hstmt = hstmts[id - 1];
	SQLRETURN	rc;
	char		sql[100];
	SQLPOINTER	paramid;

	snprintf(sql, sizeof(sql),
			 "INSERT INTO lo_interleaved_tab VALUES (%d, ?)", id);
	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_BINARY,
						  SQL_LONGVARBINARY, 0, 0, (SQLPOINTER) 1, 0, &cbParam);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecute(hstmt);
	if (SQL_NEED_DATA == rc)
		rc = SQLParamData(hstmt, &paramid);
	if (SQL_NEED_DATA != rc)
	{
		print_diag("SQL_NEED_DATA expected", SQL_HANDLE_STMT, hstmt);
		exit(1);
	}
}

static void
put_piece(int id, char *piece)
{
	SQLRETURN	rc;

	rc = SQLPutData(hstmts[id - 1], piece, strlen(piece));
	CHECK_STMT_RESULT(rc, "SQLPutData failed", hstmts[id - 1]);
}

/* Run a statement on the given handle and print its result, if any */
static void
exec_direct(HSTMT hstmt, char *sql, int print)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	if (print)
		print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
end_insert(int id)
{
	SQLRETURN	rc;
	SQLPOINTER	paramid;

	rc = SQLParamData(hstmts[id - 1], &paramid);
	CHECK_STMT_RESULT(rc, "SQLParamData failed", hstmts[id - 1]);
}

static void
start_select(int id)
{
	HSTMT		hstmt = hstmts[id - 1];
	SQLRETURN	rc;
	char		sql[100];

	snprintf(sql, sizeof(sql),
			 "SELECT large_data FROM lo_interleaved_tab WHERE id = %d", id);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
}

static void
get_piece(int id, SQLLEN len)
{
	SQLRETURN	rc;
	char		buf[100];
	SQLLEN		ind;

	rc = SQLGetData(hstmts[id - 1], 1, SQL_C_BINARY, buf, len, &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmts[id - 1]);
	printf("row %d: %.*s%s\n", id, (int) (ind < len ? ind : len), buf,
		   SQL_SUCCESS == rc ? "" : " ...");
}

int main(int argc, char **argv)
{
	int			rc;
	int			i;
	HSTMT		hstmt;

	test_connect();

	for (i = 0; i < NSTMTS; i++)
	{
		rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmts[i]);
		if (!SQL_SUCCEEDED(rc))
		{
			print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
			exit(1);
		}
	}
	hstmt = hstmts[0];

	exec_direct(hstmt, "CREATE TEMPORARY TABLE lo_interleaved_tab "
				"(id int4, large_data lo)", 0);

	/*
	 * Write three large objects. The second one is complete, and its
	 * transaction committed, between the two pieces of the first one.
	 * The third one is begun after that.
	 */
	printf("writing\n");
	start_insert(1);
	put_piece(1, "first piece of 1, ");
	start_insert(2);
	put_piece(2, "the only piece of 2");
	end_insert(2);
	start_insert(3);
	put_piece(3, "first piece of 3, ");
	put_piece(1, "second piece of 1");
	put_piece(3, "second piece of 3");
	end_insert(3);
	end_insert(1);
	for (i = 0; i < NSTMTS; i++)
	{
		rc = SQLFreeStmt(hstmts[i], SQL_RESET_PARAMS);
		CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmts[i]);
	}

	exec_direct(hstmt, "SELECT id, encode(lo_get(large_data), 'escape') "
				"FROM lo_interleaved_tab ORDER BY id", 1);

	/* Read them in the same order */
	printf("reading\n");
	start_select(1);
	get_piece(1, 17);
	start_select(2);
	get_piece(2, 100);
	start_select(3);
	get_piece(3, 17);
	get_piece(1, 100);
	get_piece(3, 100);
	for (i = 0; i < NSTMTS; i++)
	{
		rc = SQLFreeStmt(hstmts[i], SQL_CLOSE);
		CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmts[i]);
	}

	/*
	 * Remove the large object of an upload between its two pieces, from
	 * another statement. lo_known lists the large objects that are not
	 * the upload's.
	 */
	printf("writing to a large object that is gone\n");
	exec_direct(hstmts[1], "CREATE TEMPORARY TABLE lo_known AS "
				"SELECT oid AS o FROM pg_largeobject_metadata", 0);
	start_insert(1);
	put_piece(1, "first piece of 4, ");
	exec_direct(hstmts[1], "SELECT lo_unlink(oid) "
				"FROM pg_largeobject_metadata "
				"WHERE oid NOT IN (SELECT o FROM lo_known)", 0);
	rc = SQLPutData(hstmts[0], "second piece of 4", 17);
	if (SQL_SUCCEEDED(rc))
		printf("SQLPutData succeeded\n");
	else
	{
		char		sqlstate[6];
		SQLINTEGER	nativeerror;
		SQLSMALLINT	textlen;

		/* Only the SQLSTATE: a message may name the large object */
		SQLGetDiagRec(SQL_HANDLE_STMT, hstmts[0], 1, (SQLCHAR *) sqlstate,
					  &nativeerror, NULL, 0, &textlen);
		printf("SQLPutData failed with %s\n", sqlstate);
	}
	/* The other statements of the connection keep working */
	exec_direct(hstmts[1], "SELECT count(*) FROM lo_interleaved_tab", 1);
	rc = SQLFreeStmt(hstmts[0], SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmts[0]);

	/* Clean up */
	test_disconnect();

	return 0;
}
