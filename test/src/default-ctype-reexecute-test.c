/*
 * A column bound as SQL_C_DEFAULT keeps its buffer for as long as the
 * binding is in effect: through SQL_CLOSE, another SQLExecDirect, another
 * description of the column, SQLMoreResults and a fetch by bookmark. The
 * column can get a wider type in that time. A fixed-length C type that is
 * wider than the type the buffer was bound for must be refused with
 * 07006. The rule holds for any BufferLength. The application may pass 0,
 * which ODBC allows for fixed-length C types, or the length of a whole
 * column-wise array. The rule also holds for a binding made with
 * SQLSetDescRec. A binding made for a new query is sized for that query
 * and must work.
 *
 * SQLGetData with SQL_C_DEFAULT and BufferLength 0 must be refused in the
 * same way after the same text runs again. That holds when the
 * application asked only for the column's label or name. It holds when
 * SQLMoreResults returned SQL_NO_DATA between the two executions. It
 * holds on the next result of a parameter array. SQLGetData must work
 * after the column is described again. It must work on the first result
 * of a batch whose second result was described before the batch was
 * executed again.
 *
 * Each case puts 0x5a guard bytes after the buffer and reports whether
 * the driver wrote over them.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

/* 0x4141414142424242, an int8 whose upper half is stored past an SQLINTEGER */
#define WIDE_VALUE "4702111234491826754"

static HSTMT hstmt = SQL_NULL_HSTMT;

static struct
{
	SQLINTEGER	value;
	unsigned char guard[12];
}			out;
static SQLLEN ind;

static void
exec(HSTMT h, const char *sql)
{
	SQLRETURN	rc = SQLExecDirect(h, (SQLCHAR *) sql, SQL_NTS);

	CHECK_STMT_RESULT(rc, (char *) sql, h);
}

/* A new table with one int4 row, value 1. */
static void
reset_table(void)
{
	exec(hstmt, "DROP TABLE IF EXISTS default_ctype_reexecute");
	exec(hstmt, "CREATE TABLE default_ctype_reexecute (c int4)");
	exec(hstmt, "INSERT INTO default_ctype_reexecute VALUES (1)");
}

/* The table's owner widens the column from a session of their own. */
static void
widen_from_second_connection(void)
{
	SQLHDBC		conn2 = SQL_NULL_HDBC;
	HSTMT		hstmt2 = SQL_NULL_HSTMT;
	SQLCHAR		dsn[1024];
	SQLRETURN	rc;

	snprintf((char *) dsn, sizeof(dsn), "DSN=%s", get_test_dsn());
	rc = SQLAllocHandle(SQL_HANDLE_DBC, env, &conn2);
	CHECK_CONN_RESULT(rc, "failed to allocate second connection", conn2);
	rc = SQLDriverConnect(conn2, NULL, dsn, SQL_NTS, NULL, 0, NULL,
						  SQL_DRIVER_NOPROMPT);
	CHECK_CONN_RESULT(rc, "second SQLDriverConnect failed", conn2);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn2, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn2);
	/* fail rather than wait if the first connection holds a lock */
	exec(hstmt2, "SET lock_timeout = '10s'");
	exec(hstmt2, "ALTER TABLE default_ctype_reexecute ALTER COLUMN c "
		 "TYPE int8 USING " WIDE_VALUE);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	SQLDisconnect(conn2);
	SQLFreeHandle(SQL_HANDLE_DBC, conn2);
}

static int
guard_touched(const unsigned char *guard, size_t len)
{
	size_t		i;

	for (i = 0; i < len; i++)
		if (guard[i] != 0x5a)
			return 1;
	return 0;
}

static void
report(const char *label, SQLRETURN rc, const unsigned char *guard,
	   size_t len)
{
	printf("%s: ", label);
	if (SQL_SUCCEEDED(rc))
		printf("succeeded");
	else
	{
		SQLCHAR		state[6] = "";
		SQLINTEGER	native;
		SQLCHAR		msg[256];
		SQLSMALLINT	msglen;

		SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, state, &native,
					  msg, sizeof(msg), &msglen);
		printf("failed, SQLSTATE=%s", (char *) state);
	}
	printf(", bytes after the buffer: %s\n",
		   guard_touched(guard, len) ? "overwritten" : "untouched");
}

static void
describe(int col)
{
	SQLSMALLINT	sqltype;
	SQLRETURN	rc;

	rc = SQLDescribeCol(hstmt, col, NULL, 0, NULL, &sqltype, NULL, NULL,
						NULL);
	CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", hstmt);
}

static void
bind_default(void)
{
	SQLRETURN	rc;

	rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
}

static void
fetch_and_close(void)
{
	SQLRETURN	rc = SQLFetch(hstmt);

	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
end_case(void)
{
	SQLFreeStmt(hstmt, SQL_CLOSE);
	SQLFreeStmt(hstmt, SQL_UNBIND);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
}

#define SELECT_C "SELECT c FROM default_ctype_reexecute"

int
main(int argc, char **argv)
{
	SQLRETURN	rc;

	/*
	 * Without a cursor the first connection does not hold a lock on the
	 * table between the statements, so the ALTER TABLE does not wait.
	 */
	test_connect_ext("UseDeclareFetch=0");
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* 1. The same text executed again after the column was widened. */
	reset_table();
	exec(hstmt, SELECT_C);
	describe(1);
	bind_default();
	fetch_and_close();
	widen_from_second_connection();
	memset(&out, 0x5a, sizeof(out));
	exec(hstmt, SELECT_C);
	rc = SQLFetch(hstmt);
	report("executed again", rc, out.guard, sizeof(out.guard));
	end_case();

	/* 2. As 1, but the column is described again before the fetch. */
	reset_table();
	exec(hstmt, SELECT_C);
	describe(1);
	bind_default();
	fetch_and_close();
	widen_from_second_connection();
	memset(&out, 0x5a, sizeof(out));
	exec(hstmt, SELECT_C);
	describe(1);
	rc = SQLFetch(hstmt);
	report("executed again and described again", rc, out.guard,
		   sizeof(out.guard));
	end_case();

	/* 3. Bound before the column is described for the first time. */
	reset_table();
	bind_default();
	exec(hstmt, SELECT_C);
	describe(1);
	fetch_and_close();
	widen_from_second_connection();
	memset(&out, 0x5a, sizeof(out));
	exec(hstmt, SELECT_C);
	rc = SQLFetch(hstmt);
	report("bound before described, executed again", rc, out.guard,
		   sizeof(out.guard));
	end_case();

	/* 4. The next result of a batch has a wider column. */
	exec(hstmt, "SELECT 1::int4; SELECT " WIDE_VALUE "::int8");
	describe(1);
	bind_default();
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLMoreResults(hstmt);
	CHECK_STMT_RESULT(rc, "SQLMoreResults failed", hstmt);
	memset(&out, 0x5a, sizeof(out));
	rc = SQLFetch(hstmt);
	report("next result", rc, out.guard, sizeof(out.guard));
	end_case();

	/*
	 * 5. The next result has a text column. The driver stores at most
	 * BufferLength bytes of a text value, so the fetch must work.
	 */
	{
		struct
		{
			char		text[8];
			unsigned char guard[8];
		}			t;

		exec(hstmt, "SELECT 1::int4; SELECT 'abc'::text");
		describe(1);
		rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, t.text, sizeof(t.text),
						&ind);
		CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		rc = SQLMoreResults(hstmt);
		CHECK_STMT_RESULT(rc, "SQLMoreResults failed", hstmt);
		memset(&t, 0x5a, sizeof(t));
		rc = SQLFetch(hstmt);
		report("next result of type text", rc, t.guard, sizeof(t.guard));
		end_case();
	}

	/* 6. Unbound and bound again for a new query of another type. */
	{
		struct
		{
			SQLDOUBLE	value;
			unsigned char guard[8];
		}			d;

		exec(hstmt, "SELECT 1::int4");
		describe(1);
		bind_default();
		fetch_and_close();
		rc = SQLFreeStmt(hstmt, SQL_UNBIND);
		CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
		memset(&d, 0x5a, sizeof(d));
		rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, &d.value, 0, &ind);
		CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
		exec(hstmt, "SELECT 2.5::float8");
		rc = SQLFetch(hstmt);
		report("bound again for a float8 query", rc, d.guard,
			   sizeof(d.guard));
		printf("value %g\n", d.value);
		end_case();
	}

	/* 7. SQLGetData with BufferLength 4 into a wider column. */
	exec(hstmt, "SELECT " WIDE_VALUE "::int8");
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	memset(&out, 0x5a, sizeof(out));
	rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value,
					sizeof(out.value), &ind);
	report("SQLGetData with BufferLength 4", rc, out.guard,
		   sizeof(out.guard));
	end_case();

	/* 8. A fetch by bookmark after the column was widened. */
	{
		char		bookmark[14];
		SQLLEN		bookmark_ind;

		reset_table();
		end_case();
		rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
							(SQLPOINTER) SQL_CURSOR_STATIC, 0);
		CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
		rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
							(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
		CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
		rc = SQLSetStmtAttr(hstmt, SQL_ATTR_USE_BOOKMARKS,
							(SQLPOINTER) SQL_UB_VARIABLE, 0);
		CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
		exec(hstmt, SELECT_C);
		describe(1);
		rc = SQLBindCol(hstmt, 0, SQL_C_VARBOOKMARK, bookmark,
						sizeof(bookmark), &bookmark_ind);
		CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
		bind_default();
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		widen_from_second_connection();
		memset(&out, 0x5a, sizeof(out));
		rc = SQLBulkOperations(hstmt, SQL_FETCH_BY_BOOKMARK);
		report("fetch by bookmark", rc, out.guard, sizeof(out.guard));
		end_case();
	}

	/*
	 * 9. A column-wise array of four rows, bound with the length of the
	 * whole array as BufferLength, executed again after the column was
	 * widened. The driver stores each row at a multiple of the length of
	 * the fetched C type, so four int8 values do not fit in the array.
	 */
	{
		struct
		{
			SQLINTEGER	values[4];
			unsigned char guard[16];
		}			a;
		SQLLEN		inds[4];

		reset_table();
		exec(hstmt,
			 "INSERT INTO default_ctype_reexecute VALUES (2), (3), (4)");
		rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE,
							(SQLPOINTER) 4, 0);
		CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
		exec(hstmt, SELECT_C " ORDER BY 1");
		describe(1);
		rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, a.values,
						sizeof(a.values), inds);
		CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
		fetch_and_close();
		widen_from_second_connection();
		memset(&a, 0x5a, sizeof(a));
		exec(hstmt, SELECT_C " ORDER BY 1");
		rc = SQLFetch(hstmt);
		report("array with the array's length as BufferLength", rc,
			   a.guard, sizeof(a.guard));
		end_case();
	}

	/* 10. As 1, but bound through the ARD with SQLSetDescRec. */
	{
		SQLHDESC	ard;

		reset_table();
		exec(hstmt, SELECT_C);
		describe(1);
		rc = SQLGetStmtAttr(hstmt, SQL_ATTR_APP_ROW_DESC, &ard, 0, NULL);
		CHECK_STMT_RESULT(rc, "SQLGetStmtAttr failed", hstmt);
		rc = SQLSetDescRec(ard, 1, SQL_C_DEFAULT, 0, 0, 0, 0, &out.value,
						   &ind, &ind);
		CHECK_STMT_RESULT(rc, "SQLSetDescRec failed", hstmt);
		fetch_and_close();
		widen_from_second_connection();
		memset(&out, 0x5a, sizeof(out));
		exec(hstmt, SELECT_C);
		rc = SQLFetch(hstmt);
		report("bound with SQLSetDescRec, executed again", rc, out.guard,
			   sizeof(out.guard));
		end_case();
	}

	/* 11. As 8, but the column is bound first and never described. */
	{
		char		bookmark[14];
		SQLLEN		bookmark_ind;

		reset_table();
		end_case();
		rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
							(SQLPOINTER) SQL_CURSOR_STATIC, 0);
		CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
		rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
							(SQLPOINTER) SQL_CONCUR_ROWVER, 0);
		CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
		rc = SQLSetStmtAttr(hstmt, SQL_ATTR_USE_BOOKMARKS,
							(SQLPOINTER) SQL_UB_VARIABLE, 0);
		CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
		rc = SQLBindCol(hstmt, 0, SQL_C_VARBOOKMARK, bookmark,
						sizeof(bookmark), &bookmark_ind);
		CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
		bind_default();
		exec(hstmt, SELECT_C);
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		widen_from_second_connection();
		memset(&out, 0x5a, sizeof(out));
		rc = SQLBulkOperations(hstmt, SQL_FETCH_BY_BOOKMARK);
		report("fetch by bookmark, never described", rc, out.guard,
			   sizeof(out.guard));
		end_case();
	}

	/*
	 * 12. SQLGetData with BufferLength 0, sized from the description of
	 * the first execution, after the same text is executed again.
	 */
	reset_table();
	exec(hstmt, SELECT_C);
	describe(1);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	widen_from_second_connection();
	exec(hstmt, SELECT_C);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	memset(&out, 0x5a, sizeof(out));
	rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
	report("SQLGetData with BufferLength 0, executed again", rc, out.guard,
		   sizeof(out.guard));
	end_case();

	/*
	 * 13. As 12, but the application asks for the column's label, which
	 * does not tell it the type, before the fetch.
	 */
	{
		SQLCHAR		label[64];

		reset_table();
		exec(hstmt, SELECT_C);
		describe(1);
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
		rc = SQLFreeStmt(hstmt, SQL_CLOSE);
		CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
		widen_from_second_connection();
		exec(hstmt, SELECT_C);
		rc = SQLColAttribute(hstmt, 1, SQL_DESC_LABEL, label,
							 sizeof(label), NULL, NULL);
		CHECK_STMT_RESULT(rc, "SQLColAttribute failed", hstmt);
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		memset(&out, 0x5a, sizeof(out));
		rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
		report("SQLGetData with BufferLength 0, label asked", rc,
			   out.guard, sizeof(out.guard));
		end_case();
	}

	/* 14. As 12, but the same text is prepared and executed again. */
	reset_table();
	exec(hstmt, SELECT_C);
	describe(1);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	widen_from_second_connection();
	rc = SQLPrepare(hstmt, (SQLCHAR *) SELECT_C, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	memset(&out, 0x5a, sizeof(out));
	rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
	report("SQLGetData with BufferLength 0, prepared again", rc,
		   out.guard, sizeof(out.guard));
	end_case();

	/*
	 * 15. As 12, but the column is described again, and the application
	 * reads it into a buffer for the type it is told.
	 */
	{
		struct
		{
			SQLBIGINT	value;
			unsigned char guard[8];
		}			b;

		reset_table();
		exec(hstmt, SELECT_C);
		describe(1);
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
		rc = SQLFreeStmt(hstmt, SQL_CLOSE);
		CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
		widen_from_second_connection();
		exec(hstmt, SELECT_C);
		describe(1);
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		memset(&b, 0x5a, sizeof(b));
		rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &b.value, 0, &ind);
		report("SQLGetData with BufferLength 0, described again", rc,
			   b.guard, sizeof(b.guard));
		printf("value %lld\n", (long long) b.value);
		end_case();
	}

	/*
	 * 16. A parameter array whose second value widens the result column.
	 * The application described the first result, and reads the second
	 * with SQLGetData and BufferLength 0.
	 */
	{
		char		values[2][32] = {"3", WIDE_VALUE};
		SQLLEN		lengths[2] = {SQL_NTS, SQL_NTS};

		reset_table();
		rc = SQLSetStmtAttr(hstmt, SQL_ATTR_PARAMSET_SIZE, (SQLPOINTER) 2,
							0);
		CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
		rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR,
							  SQL_INTEGER, 0, 0, values, sizeof(values[0]),
							  lengths);
		CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
		rc = SQLPrepare(hstmt, (SQLCHAR *)
						"SELECT c * ? FROM default_ctype_reexecute",
						SQL_NTS);
		CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
		rc = SQLExecute(hstmt);
		CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
		describe(1);
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
		rc = SQLMoreResults(hstmt);
		CHECK_STMT_RESULT(rc, "SQLMoreResults failed", hstmt);
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		memset(&out, 0x5a, sizeof(out));
		rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
		report("SQLGetData with BufferLength 0, next result of an array",
			   rc, out.guard, sizeof(out.guard));
		end_case();
	}

	/*
	 * 17. As 12, but the application asks SQLDescribeCol only for the
	 * column's name before the fetch.
	 */
	{
		SQLCHAR		name[64];

		reset_table();
		exec(hstmt, SELECT_C);
		describe(1);
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
		CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
		rc = SQLFreeStmt(hstmt, SQL_CLOSE);
		CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
		widen_from_second_connection();
		exec(hstmt, SELECT_C);
		rc = SQLDescribeCol(hstmt, 1, name, sizeof(name), NULL, NULL,
							NULL, NULL, NULL);
		CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", hstmt);
		rc = SQLFetch(hstmt);
		CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
		memset(&out, 0x5a, sizeof(out));
		rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
		report("SQLGetData with BufferLength 0, name described", rc,
			   out.guard, sizeof(out.guard));
		end_case();
	}

	/*
	 * 18. As 12, but SQLMoreResults returns SQL_NO_DATA before the same
	 * text is executed again.
	 */
	reset_table();
	exec(hstmt, SELECT_C);
	describe(1);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
	CHECK_STMT_RESULT(rc, "SQLGetData failed", hstmt);
	rc = SQLMoreResults(hstmt);
	if (SQL_NO_DATA != rc)
		CHECK_STMT_RESULT(rc, "SQLMoreResults failed", hstmt);
	widen_from_second_connection();
	exec(hstmt, SELECT_C);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	memset(&out, 0x5a, sizeof(out));
	rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
	report("SQLGetData with BufferLength 0, after SQL_NO_DATA", rc,
		   out.guard, sizeof(out.guard));
	end_case();

	/*
	 * 19. A prepared batch is executed again after the application
	 * described its second result, a text column. The first result is
	 * read as the integer it was first described as.
	 */
	rc = SQLPrepare(hstmt, (SQLCHAR *) "SELECT 1::int4; SELECT 'abc'::text",
					SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	describe(1);
	rc = SQLMoreResults(hstmt);
	CHECK_STMT_RESULT(rc, "SQLMoreResults failed", hstmt);
	describe(1);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);
	memset(&out, 0x5a, sizeof(out));
	rc = SQLGetData(hstmt, 1, SQL_C_DEFAULT, &out.value, 0, &ind);
	report("SQLGetData of a batch executed again", rc, out.guard,
		   sizeof(out.guard));
	printf("value %d\n", (int) out.value);
	end_case();

	exec(hstmt, "DROP TABLE default_ctype_reexecute");
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();
	return 0;
}
