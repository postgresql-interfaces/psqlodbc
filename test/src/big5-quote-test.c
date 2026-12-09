/*
 * Test that a value written into a literal can't end the literal when the
 * client encoding is BIG5.
 *
 * The server takes a byte of 0x80 or above and the byte that follows it,
 * unless that byte is zero, as one BIG5 character, and a database whose
 * encoding is EUC_TW or MULE_INTERNAL accepts the pair even when the
 * second byte is not in BIG5's range for one. The driver must read such a
 * pair the same way:
 *
 *   - A quote after a lead byte is part of the character. If the driver
 *     doubles it, the second quote ends the literal and the rest of the
 *     value is run as SQL.
 *   - A value that ends with a lead byte makes the closing quote part of
 *     the character, so the literal goes on into the statement, up to the
 *     next quote. Such a value is refused.
 *
 * Both are checked for a bound parameter that the driver substitutes into
 * the statement itself, which it does for a static cursor, and for the
 * name arguments of a catalog function. A database in UTF8 rejects these
 * byte pairs, so the test creates its own database in EUC_TW.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define BIG5_DB "psqlodbc_big5_quote"

/* two BIG5 characters; the second byte of the last one is a backslash */
#define BIG5_NAME	"\xa5\x40\xa5\x5c"

/* what a value runs when it gets out of its literal */
#define INJECT(table) \
	"; CREATE TABLE injected_by_" table " AS SELECT 1 AS id; --"

/* 0xa5 0x40 is a BIG5 character, so the quote after it stands alone */
#define CHAR_THEN_QUOTE(table)	"\xa5\x40" "'" INJECT(table)
/* 0xa5 0x27 is one character for the server */
#define LEAD_THEN_QUOTE(table)	"\xa5" "'" INJECT(table)
/* the closing quote of this value would be the second byte of 0xa5 ... */
#define LEAD_AT_END				"\xa5"
/* ... and the literal would end at the opening quote of this one */
#define AFTER_LEAD_AT_END(table)	" OR true" INJECT(table)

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

/* Print the result of a call that may fail, or its error */
static void
print_outcome(SQLRETURN rc, HSTMT hstmt)
{
	if (SQL_SUCCEEDED(rc))
		print_result(hstmt);
	else
		print_diag("failed", SQL_HANDLE_STMT, hstmt);
}

/* Look an account up by name, and by another column when other is given */
static void
lookup(char *name, char *other)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		cbName = SQL_NTS, cbOther = SQL_NTS;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/* with a static cursor the driver substitutes the parameters itself */
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);

	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  100, 0, name, 0, &cbName);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	if (other)
	{
		rc = SQLBindParameter(hstmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR,
							  SQL_VARCHAR, 100, 0, other, 0, &cbOther);
		CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
		rc = SQLExecDirect(hstmt, (SQLCHAR *)
			"SELECT id FROM big5_accounts WHERE name = ? OR note = ?", SQL_NTS);
	}
	else
		rc = SQLExecDirect(hstmt, (SQLCHAR *)
			"SELECT id FROM big5_accounts WHERE name = ?", SQL_NTS);
	print_outcome(rc, hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

/*
 * Prepare a statement with one value bound, print how many parameter
 * markers the driver counts in it, and run it. The driver substitutes the
 * value itself, as for lookup().
 */
static void
count_and_run(char *sql, char *value)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	SQLLEN		cbValue = SQL_NTS;
	SQLSMALLINT	nparams;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);
	rc = SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
						(SQLPOINTER) SQL_CURSOR_STATIC, 0);
	CHECK_STMT_RESULT(rc, "SQLSetStmtAttr failed", hstmt);

	rc = SQLPrepare(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrepare failed", hstmt);
	rc = SQLNumParams(hstmt, &nparams);
	CHECK_STMT_RESULT(rc, "SQLNumParams failed", hstmt);
	printf("parameter markers: %d\n", (int) nparams);

	rc = SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR,
						  100, 0, value, 0, &cbValue);
	CHECK_STMT_RESULT(rc, "SQLBindParameter failed", hstmt);
	rc = SQLExecute(hstmt);
	print_outcome(rc, hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

/* List the tables in a schema whose name is schemalen bytes long */
static void
list_tables_counted(char *schema, SQLSMALLINT schemalen, char *table)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLTables(hstmt, NULL, 0,
				   (SQLCHAR *) schema, schemalen,
				   (SQLCHAR *) table, SQL_NTS,
				   (SQLCHAR *) "TABLE", SQL_NTS);
	print_outcome(rc, hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

/* List the tables in a schema */
static void
list_tables(char *schema, char *table)
{
	list_tables_counted(schema, SQL_NTS, table);
}

/* Name a cursor; the driver writes the name between double quotes */
static void
name_cursor(char *name)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLSetCursorName(hstmt, (SQLCHAR *) name, SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		printf("cursor name accepted\n");
	else
		print_diag("failed", SQL_HANDLE_STMT, hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

/*
 * List the foreign keys of a table. The driver keeps the schema name in a
 * buffer of 64 bytes for this, and cuts a longer one.
 */
static void
list_foreign_keys(char *schema, char *table)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLForeignKeys(hstmt, NULL, 0, NULL, 0, NULL, 0,
						NULL, 0,
						(SQLCHAR *) schema, SQL_NTS,
						(SQLCHAR *) table, SQL_NTS);
	print_outcome(rc, hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

/* List the primary key of a table, whose name is not a search pattern */
static void
list_primary_key(char *schema, char *table)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLPrimaryKeys(hstmt, NULL, 0,
						(SQLCHAR *) schema, SQL_NTS,
						(SQLCHAR *) table, SQL_NTS);
	print_outcome(rc, hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
}

/*
 * Name a cursor while the session is in SQL_ASCII, where every byte is a
 * character, and run a query under the name after the session has
 * changed to BIG5. SQL_ASCII stands in for a single-byte encoding such as
 * LATIN1, which an EUC_TW database refuses as the client encoding.
 *
 * In BIG5 the name ends inside a character, so it cannot be written
 * between double quotes in the DECLARE of the query. The query must fail
 * with 34000, as SQLSetCursorName does for such a name.
 */
static void
declare_after_encoding_change(void)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;

	test_connect_ext("Database=" BIG5_DB ";UseDeclareFetch=1"
					 ";ConnSettings={set client_encoding to 'SQL_ASCII'}");
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLSetCursorName(hstmt, (SQLCHAR *) "c" LEAD_AT_END, SQL_NTS);
	if (SQL_SUCCEEDED(rc))
		printf("cursor name accepted in SQL_ASCII\n");
	else
		print_diag("failed", SQL_HANDLE_STMT, hstmt);
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SET client_encoding TO 'BIG5'", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SET client_encoding failed", hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	rc = SQLExecDirect(hstmt, (SQLCHAR *) "SELECT 1", SQL_NTS);
	print_outcome(rc, hstmt);
	SQLFreeStmt(hstmt, SQL_CLOSE);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
	test_disconnect();
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		long_schema[80];

#ifdef WIN32
	/*
	 * The Windows driver manager converts what the ANSI functions are given
	 * to UTF-16 in the system code page before a Unicode driver sees it, so
	 * the BIG5 bytes would never reach the driver. Only the ANSI driver can
	 * be tested here.
	 */
	if (!IsAnsi())
	{
		printf("Skipped, the Unicode driver gets the BIG5 values "
			   "in the system code page on Windows\n");
		return 0;
	}
#endif

	/* the C locale goes with every encoding */
	exec_on_default_db("DROP DATABASE IF EXISTS " BIG5_DB);
	exec_on_default_db("CREATE DATABASE " BIG5_DB " ENCODING 'EUC_TW' "
					   "LC_COLLATE 'C' LC_CTYPE 'C' TEMPLATE template0");

	test_connect_ext("Database=" BIG5_DB
					 ";ConnSettings={set client_encoding to 'BIG5'}");
	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"CREATE TABLE big5_accounts AS "
		"SELECT 1 AS id, '" BIG5_NAME "'::text AS name, 'none'::text AS note",
		SQL_NTS);
	CHECK_STMT_RESULT(rc, "CREATE TABLE failed", hstmt);

	printf("\nParameter of BIG5 characters\n");
	lookup(BIG5_NAME, NULL);
	printf("\nParameter with a quote after a BIG5 character\n");
	lookup(CHAR_THEN_QUOTE("param_char"), NULL);
	printf("\nParameter with a quote after a BIG5 lead byte\n");
	lookup(LEAD_THEN_QUOTE("param_lead"), NULL);
	printf("\nParameter that ends with a BIG5 lead byte\n");
	lookup(LEAD_AT_END, AFTER_LEAD_AT_END("param_end"));

	/*
	 * For the server 0xa2 and the newline after it are one character, so
	 * the comment goes on to the next newline. In the first statement the
	 * comment holds 'y and the constant goes on at the quote after it, as
	 * 'x ? '. In the second it holds the quote that would otherwise
	 * continue 'x', and the marker after it is a parameter.
	 */
	printf("\nComment that ends with a BIG5 lead byte after a constant\n");
	count_and_run("SELECT 'x' --\xa2\n'y\n' ? ' AS c",
				  "v");
	count_and_run("SELECT 'x' --\xa2\n'\n, ? AS d --'",
				  "v");

	printf("\nTable name with a quote after a BIG5 character\n");
	list_tables("public", CHAR_THEN_QUOTE("pattern_char"));
	list_primary_key("public", CHAR_THEN_QUOTE("name_char"));
	printf("\nTable name with a quote after a BIG5 lead byte\n");
	list_tables("public", LEAD_THEN_QUOTE("pattern_lead"));
	list_primary_key("public", LEAD_THEN_QUOTE("name_lead"));
	printf("\nSchema name that ends with a BIG5 lead byte\n");
	list_tables(LEAD_AT_END, AFTER_LEAD_AT_END("pattern_end"));
	list_primary_key(LEAD_AT_END, AFTER_LEAD_AT_END("name_end"));

	/*
	 * The length counts a NUL after the lead byte. The query text ends at
	 * the NUL, so the closing quote follows the lead byte.
	 */
	printf("\nSchema name with a NUL after a BIG5 lead byte\n");
	list_tables_counted("x" LEAD_AT_END, 3, AFTER_LEAD_AT_END("counted"));

	printf("\nCursor name of BIG5 characters\n");
	name_cursor("c" BIG5_NAME);
	printf("\nCursor name that ends with a BIG5 lead byte\n");
	name_cursor("c" LEAD_AT_END);

	/* 63 bytes and a BIG5 character, of which 64 bytes fit the buffer */
	printf("\nSchema name that the driver cuts after a BIG5 lead byte\n");
	memset(long_schema, 'a', 63);
	strcpy(long_schema + 63, "\xa5\x40");
	list_foreign_keys(long_schema, AFTER_LEAD_AT_END("name_cut"));

	printf("\nTables created by the values\n");
	rc = SQLExecDirect(hstmt, (SQLCHAR *)
		"SELECT tablename FROM pg_tables "
		"WHERE tablename LIKE 'injected_by_%' ORDER BY 1", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SELECT failed", hstmt);
	print_result(hstmt);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_CONN_RESULT(rc, "SQLFreeHandle failed", conn);
	test_disconnect();

	printf("\nCursor name that ends with a BIG5 lead byte after the "
		   "encoding changes to BIG5\n");
	declare_after_encoding_change();

	test_drop_db(BIG5_DB);

	return 0;
}
