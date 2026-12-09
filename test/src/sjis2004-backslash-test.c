/*
 * Test that a value can't carry a backslash past the driver when the
 * client encoding is SHIFT_JIS_2004 and the database is in UTF8.
 *
 * The server converts the SHIFT_JIS_2004 character 0x81 0x5F to the ASCII
 * backslash. The driver reads the two bytes as one character and does not
 * double them, so where the server takes a backslash as an escape, the
 * converted character escapes the byte after it, which can be the quote
 * that ends the literal. Such a value is refused:
 *
 *   - a bound parameter that the driver substitutes into the statement
 *     itself, which it does for a static cursor, when
 *     standard_conforming_strings is off;
 *   - a name argument of a catalog function, whatever the setting is,
 *     because a search pattern goes to LIKE, which takes a backslash as
 *     its escape character.
 *
 * The same value is accepted, and reaches the server as written, when
 * standard_conforming_strings is on, and under SJIS, whose conversion to
 * UTF8 makes 0x81 0x5F a full-width backslash.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define SJIS2004_DB "psqlodbc_sjis2004_backslash"

/* the character that the server converts to a backslash */
#define BACKSLASH_CHAR	"\x81\x5f"
/* an ideographic space, another character with the same first byte */
#define OTHER_CHAR		"\x81\x40"

/*
 * Return whether the server accepts standard_conforming_strings off. The
 * backslash the server reads in this character ends a literal only with
 * that setting off, and PostgreSQL 19 refuses it.
 */
static int
server_allows_scs_off(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt,
		(SQLCHAR *) "SET standard_conforming_strings TO off", SQL_NTS);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();
	return SQL_SUCCEEDED(rc);
}

/* Run a statement on a connection to the default database, and leave it */
static void
exec_on_default_db(const char *sql)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect();
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, (char *) sql, hstmt);
	SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	test_disconnect();
}

/* Connect to the test database with a client encoding and setting */
static void
connect_with(const char *encoding, const char *scs)
{
	char		params[256];

	snprintf(params, sizeof(params),
			 "Database=" SJIS2004_DB ";ConnSettings={set client_encoding to"
			 " '%s';set standard_conforming_strings to %s}", encoding, scs);
	test_connect_ext(params);
}

/* Print the result of a call that may fail, or its error */
static void
print_outcome(SQLRETURN rc, HSTMT hstmt)
{
	if (SQL_SUCCEEDED(rc))
		print_result(hstmt);
	else
		print_diag("failed", SQL_HANDLE_STMT, hstmt);
}

/*
 * Bind value, of which hex is the hexadecimal form, and print whether the
 * server reads it as the same text as those bytes in encoding.
 */
static void
compare(char *value, const char *hex, const char *encoding)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		cbValue = SQL_NTS;
	char		sql[256];

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* with a static cursor the driver substitutes the parameters itself */
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);
	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  100, 0, value, 0, &cbValue);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);

	snprintf(sql, sizeof(sql),
			 "SELECT CASE WHEN ?::text ="
			 " convert_from(decode('%s', 'hex'), '%s')"
			 " THEN 'same text' ELSE 'other text' END",
			 hex, encoding);
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	print_outcome(rc, hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

/* List the tables of a name, which is a search pattern */
static void
list_tables(char *table)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLTables(hstmt, NULL, 0, (SQLCHAR *) "public", SQL_NTS,
				   (SQLCHAR *) table, SQL_NTS,
				   (SQLCHAR *) "TABLE", SQL_NTS);
	print_outcome(rc, hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

/* List the primary key of a table, whose name is not a search pattern */
static void
list_primary_key(char *table)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLPrimaryKeys(hstmt, NULL, 0, (SQLCHAR *) "public", SQL_NTS,
						(SQLCHAR *) table, SQL_NTS);
	print_outcome(rc, hstmt);
	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

int
main(int argc, char **argv)
{
#ifdef WIN32
	/* see big5-quote-test.c */
	if (!IsAnsi())
	{
		printf("Skipped, the Unicode driver gets the SHIFT_JIS_2004 values "
			   "in the system code page on Windows\n");
		return 0;
	}
#endif

	if (!server_allows_scs_off())
	{
		printf("Skipped, the server refuses "
			   "standard_conforming_strings off\n");
		return 0;
	}

	exec_on_default_db("DROP DATABASE IF EXISTS " SJIS2004_DB);
	exec_on_default_db("CREATE DATABASE " SJIS2004_DB " ENCODING 'UTF8' "
					   "LC_COLLATE 'C' LC_CTYPE 'C' TEMPLATE template0");

	connect_with("SHIFT_JIS_2004", "off");
	printf("\nSHIFT_JIS_2004, standard_conforming_strings off\n");
	printf("Parameter with another character after the lead byte\n");
	compare(OTHER_CHAR "n", "81406e", "SHIFT_JIS_2004");
	printf("Parameter with the character before a letter\n");
	compare(BACKSLASH_CHAR "n", "815f6e", "SHIFT_JIS_2004");
	printf("Parameter with the character before a quote\n");
	compare(BACKSLASH_CHAR "'x", "815f2778", "SHIFT_JIS_2004");
	printf("Table name with the character before a quote\n");
	list_tables(BACKSLASH_CHAR "'x");
	list_primary_key(BACKSLASH_CHAR "'x");
	test_disconnect();

	connect_with("SHIFT_JIS_2004", "on");
	printf("\nSHIFT_JIS_2004, standard_conforming_strings on\n");
	printf("Parameter with the character before a letter\n");
	compare(BACKSLASH_CHAR "n", "815f6e", "SHIFT_JIS_2004");
	printf("Table name with the character\n");
	list_tables(BACKSLASH_CHAR "n");
	test_disconnect();

	connect_with("SJIS", "off");
	printf("\nSJIS, standard_conforming_strings off\n");
	printf("Parameter with the character before a letter\n");
	compare(BACKSLASH_CHAR "n", "815f6e", "SJIS");
	test_disconnect();

	test_drop_db(SJIS2004_DB);

	return 0;
}
