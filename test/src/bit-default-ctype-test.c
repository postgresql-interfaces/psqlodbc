/*
 * A bit(1) column is reported as SQL_BIT, and a longer bit(n) column as
 * SQL_VARCHAR with a column size of n. SQL_C_DEFAULT must store the C type
 * that belongs to the reported SQL type. An application sizes its buffer
 * from the reported type, and ODBC ignores BufferLength for SQL_C_BIT. A
 * string stored for a column reported as SQL_BIT is written past the one
 * byte that the application bound.
 *
 * The same holds when the column is described from the driver's own parse
 * of the statement (Parse=1) before the statement is executed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

static void
fetch_default(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLSMALLINT	sqltype;
	SQLULEN		colsize;
	SQLLEN		ind = 0;
	size_t		i;
	int			touched = 0;
	struct
	{
		SQLCHAR		value;
		unsigned char guard[31];
	}			out;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* describe before the execution, and bind by that description */
	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLDescribeCol(hstmt, 1, NULL, 0, NULL, &sqltype, &colsize, NULL,
						NULL);
	CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", hstmt);
	printf("%s: reported as %s(%lu)", sql, datatype_str(sqltype),
		   (unsigned long) colsize);

	memset(&out, 0x5a, sizeof(out));
	rc = SQLBindCol(hstmt, 1, SQL_C_DEFAULT, &out, sizeof(out), &ind);
	CHECK_STMT_RESULT(rc, "SQLBindCol failed", hstmt);
	rc = SQLExecute(hstmt);
	CHECK_STMT_RESULT(rc, "SQLExecute failed", hstmt);
	rc = SQLFetch(hstmt);
	CHECK_STMT_RESULT(rc, "SQLFetch failed", hstmt);

	/* the description does not change with the execution */
	rc = SQLDescribeCol(hstmt, 1, NULL, 0, NULL, &sqltype, &colsize, NULL,
						NULL);
	CHECK_STMT_RESULT(rc, "SQLDescribeCol failed", hstmt);
	printf(", after execution as %s(%lu)\n", datatype_str(sqltype),
		   (unsigned long) colsize);

	if (SQL_BIT == sqltype)
	{
		for (i = 0; i < sizeof(out.guard); i++)
			if (out.guard[i] != 0x5a)
				touched = 1;
		printf("length %ld, value %d, bytes behind the SQLCHAR: %s\n",
			   (long) ind, out.value, touched ? "overwritten" : "untouched");
	}
	else
		printf("length %ld, value '%s'\n", (long) ind, (char *) &out);

	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
}

static void
fetch_all(char *extraparams)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect_ext(extraparams);

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TEMPORARY TABLE bit_default_ctype "
		"(b1 bit(1), b5 bit(5), b8 bit(8))", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"INSERT INTO bit_default_ctype "
		"VALUES (B'1', B'10101', B'11110000')", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);

	fetch_default("SELECT b1 FROM bit_default_ctype");
	fetch_default("SELECT b5 FROM bit_default_ctype");
	fetch_default("SELECT b8 FROM bit_default_ctype");

	test_disconnect();
}

int
main(int argc, char **argv)
{
	fetch_all("Parse=0");
	fetch_all("Parse=1");

	return 0;
}
