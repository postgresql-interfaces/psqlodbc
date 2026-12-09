/*
 * SQLGetDiagRecW on a record after the first, into a buffer smaller than
 * that record.
 *
 * The driver divides a long message text into records whose size is set
 * by the first read.  When a later record does not fit the caller's
 * buffer, ODBC requires SQL_SUCCESS_WITH_INFO with the text truncated to
 * the buffer and terminated.
 */
#include <stdio.h>
#include <stdlib.h>

#include "common.h"
#include <sqlucode.h>

static void
ascii_to_wchar(SQLWCHAR *dst, const char *src)
{
	while (*src)
		*dst++ = (SQLWCHAR) (unsigned char) *src++;
	*dst = 0;
}

static void
print_record(HSTMT hstmt, SQLSMALLINT recno, SQLWCHAR *text, SQLSMALLINT size)
{
	SQLWCHAR	sqlstate[6];
	SQLINTEGER	native;
	SQLSMALLINT	textlen = -1;
	SQLRETURN	rc;
	int			i;

	/* whatever the application's buffer held before the call */
	for (i = 0; i < size; i++)
		text[i] = 'Z';

	rc = SQLGetDiagRecW(SQL_HANDLE_STMT, hstmt, recno, sqlstate, &native,
						text, size, &textlen);
	printf("record %d, buffer of %d: %s, TextLength %d\n", recno, size,
		   rc == SQL_SUCCESS ? "SQL_SUCCESS" :
		   rc == SQL_SUCCESS_WITH_INFO ? "SQL_SUCCESS_WITH_INFO" : "unexpected",
		   (int) textlen);

	/* ASCII only here; stops at the terminator or the end of the buffer */
	printf("record %d text: ", recno);
	for (i = 0; i < size && text[i] != 0; i++)
		putchar(text[i]);
	printf("\n");
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		dsn[128];
	SQLWCHAR	wdsn[128];
	SQLWCHAR	wquery[64];
	SQLWCHAR	first[512];
	SQLWCHAR	second[128];

	/* a Unicode application: unixODBC calls the driver's ...W functions */
	snprintf(dsn, sizeof(dsn), "DSN=%s;", get_test_dsn());
	ascii_to_wchar(wdsn, dsn);
	SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &env);
	SQLSetEnvAttr(env, SQL_ATTR_ODBC_VERSION, (void *) SQL_OV_ODBC3, 0);
	SQLAllocHandle(SQL_HANDLE_DBC, env, &conn);
	rc = SQLDriverConnectW(conn, NULL, wdsn, SQL_NTS, NULL, 0, NULL,
						   SQL_DRIVER_COMPLETE);
	CHECK_CONN_RESULT(rc, "SQLDriverConnectW failed", conn);
	printf("connected\n");

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* the server quotes the 600-character value: 681 bytes of message text */
	ascii_to_wchar(wquery, "SELECT repeat('x', 600)::int");
	rc = SQLExecDirectW(hstmt, wquery, SQL_NTS);
	printf("SQLExecDirectW: %s\n",
		   rc == SQL_ERROR ? "SQL_ERROR" : "unexpected");

	/* 512 characters make records of 511 bytes: record 2 is the last 170 */
	print_record(hstmt, 1, first, 512);
	print_record(hstmt, 2, second, 128);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
