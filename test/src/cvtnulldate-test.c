#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define NULLDATE_ROWS	4

/*
 * Fetch dates, some of them NULL, a rowset at a time into a column-wise
 * bound array of a fixed-length C type. ODBC ignores BufferLength for
 * such a type, so each row must arrive in its own array element for
 * every BufferLength that the application passes.
 */
static void
test_block_fetch(HSTMT hstmt, const char *pgtype, SQLSMALLINT ctype,
				 const char *ctypename, size_t elemsize, SQLLEN buflen)
{
	SQLRETURN	rc;
	char		query[200];
	/* room after the NULLDATE_ROWS elements, to see what is written there */
	SQL_TIMESTAMP_STRUCT space[NULLDATE_ROWS * (NULLDATE_ROWS + 1)];
	unsigned char *buf = (unsigned char *) space;
	SQLLEN		ind[NULLDATE_ROWS];
	SQLULEN		fetched = 0;
	size_t		i;

	printf("block fetch of %s as %s, BufferLength %d\n", pgtype, ctypename,
		   (int) buflen);
	snprintf(query, sizeof(query),
			 "SELECT d::%s FROM (VALUES (1, '2026-03-01'), (2, NULL), "
			 "(3, NULL), (4, '2026-03-04')) v(id, d) ORDER BY id",
			 pgtype);

	memset(space, 0x7f, sizeof(space));
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE,
						(SQLPOINTER) NULLDATE_ROWS, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROWS_FETCHED_PTR, &fetched, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);

	rc = SQLPrepare(hstmt, (SQLCHAR *) query, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLBindCol(hstmt, 1, ctype, buf, buflen, ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	rc = SQLFetchScroll(hstmt, SQL_FETCH_NEXT, 0);
	CHECK_STMT_RESULT(rc, "SQLFetchScroll failed", hstmt);

	for (i = 0; i < fetched; i++)
	{
		SQL_DATE_STRUCT ds;

		/* a date is also how a timestamp begins */
		memcpy(&ds, buf + i * elemsize, sizeof(ds));
		printf("row %d: %04d-%02d-%02d%s\n", (int) i + 1,
			   ds.year, ds.month, ds.day,
			   SQL_NULL_DATA == ind[i] ? " (null)" : "");
		/* an empty date fills its element and has the element's length */
		if (0 == ds.year)
		{
			size_t		j;

			for (j = 0; j < elemsize; j++)
			{
				if (buf[i * elemsize + j] != 0)
				{
					printf("row %d: byte %d was not cleared\n",
						   (int) i + 1, (int) j);
					break;
				}
			}
			if (ind[i] != (SQLLEN) elemsize)
				printf("row %d: length %d, expected %d\n", (int) i + 1,
					   (int) ind[i], (int) elemsize);
		}
	}
	for (i = NULLDATE_ROWS * elemsize; i < sizeof(space); i++)
	{
		if (buf[i] != 0x7f)
		{
			printf("wrote behind the bound array, at byte %d\n", (int) i);
			break;
		}
	}

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_UNBIND);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE, (SQLPOINTER) 1, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_ROWS_FETCHED_PTR, NULL, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
}

/*
 * An SQL_C_DEFAULT buffer is sized for the type the column was described
 * with. If the column has become a date since then, a NULL in it must not
 * be stored as an empty date, which is longer than the SQLINTEGER bound.
 */
static void
test_default_ctype_altered(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	HSTMT		hstmt2 = SQL_NULL_HSTMT;
	SQLSMALLINT	sqltype;
	SQLLEN		ind = 0;
	size_t		i;
	int			touched = 0;
	struct
	{
		SQLINTEGER	value;
		unsigned char guard[8];
	}			out;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt2);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE nulldate_altered (c int4)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO nulldate_altered VALUES (NULL)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	rc = SQLPrepare(hstmt, (SQLCHAR *)
		"SELECT c FROM nulldate_altered", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLDescribeCol(hstmt, 1, NULL, 0, NULL, &sqltype, NULL, NULL, NULL);
	CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", hstmt);
	printf("described as %s\n", datatype_str(sqltype));

	memset(&out, 0x5a, sizeof(out));
	rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, &out.value, sizeof(out), &ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);

	rc = SQLExecDirect(hstmt2, (SQLCHAR *)
		"ALTER TABLE nulldate_altered ALTER COLUMN c TYPE date USING NULL",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "ALTER TABLE failed", hstmt2);

	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	rc = SQLFetch(hstmt);

	for (i = 0; i < sizeof(out.guard); i++)
		if (out.guard[i] != 0x5a)
			touched = 1;
	if (SQL_SUCCEEDED(rc))
		printf("fetch succeeded");
	else
	{
		SQLCHAR		state[6] = "";

		SQLGetDiagRec(SQL_HANDLE_STMT, hstmt, 1, state, NULL, NULL, 0, NULL);
		printf("fetch failed, SQLSTATE=%s", (char *) state);
	}
	printf(", bytes after the SQLINTEGER: %s\n",
		   touched ? "overwritten" : "untouched");

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt2);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

int main(int argc, char **argv)
{
	SQLRETURN rc;
	HSTMT hstmt = SQL_NULL_HSTMT;
	char *param1;
	SQLLEN cbParam1;

	test_connect_ext("AB=0x08;UseServerSidePrepare=1");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	if (!SQL_SUCCEEDED(rc))
	{
		print_diag("failed to allocate stmt handle", SQL_HANDLE_DBC, conn);
		exit(1);
	}

	/**** A simple query with one text param ****/

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "CREATE TEMPORARY TABLE nulldate (d date)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	/*
	 * Bind empty string to the date param. In cvt_null_date mode, the driver
	 * maps it to NULL. (In normal mode, the driver fills in the current date)
	 */
	param1 = "";
	cbParam1 = SQL_NTS;
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT,
						  SQL_C_CHAR,	/* value type */
						  SQL_CHAR,		/* param type */
						  5,			/* column size */
						  0,			/* dec digits */
						  param1,		/* param value ptr */
						  0,			/* buffer len */
						  &cbParam1		/* StrLen_or_IndPtr */);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	/* Execute */
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "INSERT INTO nulldate VALUES (?)", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);

	/* Check the resulting table */
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT d IS NULL FROM nulldate", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* Check how the NULL comes out when we read it back */
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT d FROM nulldate", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* Check 'infinity'/'-infinity' date */
	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 'infinity'::date, '-infinity'::date", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	print_result(hstmt);

	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/*
	 * NULL dates in a block fetch. The values are fixed-length, so the rows
	 * are sizeof(C type) apart and BufferLength is ignored.
	 */
	test_block_fetch(hstmt, "date", SQL_C_TYPE_DATE, "SQL_C_TYPE_DATE",
					 sizeof(SQL_DATE_STRUCT),
					 NULLDATE_ROWS * sizeof(SQL_DATE_STRUCT));
	test_block_fetch(hstmt, "date", SQL_C_TYPE_DATE, "SQL_C_TYPE_DATE",
					 sizeof(SQL_DATE_STRUCT), 0);
	test_block_fetch(hstmt, "timestamp", SQL_C_TYPE_DATE, "SQL_C_TYPE_DATE",
					 sizeof(SQL_DATE_STRUCT),
					 NULLDATE_ROWS * sizeof(SQL_DATE_STRUCT));
	test_block_fetch(hstmt, "date", SQL_C_DEFAULT, "SQL_C_DEFAULT",
					 sizeof(SQL_DATE_STRUCT),
					 NULLDATE_ROWS * sizeof(SQL_DATE_STRUCT));
	test_block_fetch(hstmt, "timestamp", SQL_C_DEFAULT, "SQL_C_DEFAULT",
					 sizeof(SQL_TIMESTAMP_STRUCT),
					 NULLDATE_ROWS * sizeof(SQL_TIMESTAMP_STRUCT));

	/*
	 * With server-side prepare the server refuses the changed result type
	 * when the statement is executed. Connect without server-side prepare,
	 * so that the fetch reaches the driver's default_ctype_for_buffer(),
	 * which refuses the column with 07006.
	 */
	test_disconnect();
	test_connect_ext("AB=0x08;UseServerSidePrepare=0");
	test_default_ctype_altered();

	/* Clean up */
	test_disconnect();

	return 0;
}
