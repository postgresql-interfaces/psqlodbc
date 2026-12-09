/*
 * Test that a catalog function answers for the object it was asked about.
 *
 * When a search finds no rows, the ANSI catalog functions search again
 * with the names in lower case, and SQLTables, SQLPrimaryKeys and
 * SQLColumns search the "public" schema in place of the schema named after
 * the user. Both are meant for an object that does not exist under the
 * names given. A table that exists and has no primary key, no index, no
 * foreign key or no such column, a view that SQLTables is not asked to
 * list, a sequence, a function without parameters, and a schema without
 * tables or functions must give an empty result, not the rows of the other
 * object.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define PRINT_RESULT_SERIES(hstmt, idarray) \
	print_result_series(hstmt, idarray, \
						sizeof(idarray) / sizeof(idarray[0]), -1, FALSE)

static HSTMT hstmt = SQL_NULL_HSTMT;

static void
exec_sql(const char *sql)
{
	SQLRETURN	rc;

	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
primary_keys(const char *schema, const char *table)
{
	SQLRETURN	rc;

	rc = SQLPrimaryKeys(hstmt, NULL, 0,
						(SQLCHAR *) schema, SQL_NTS,
						(SQLCHAR *) table, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLPrimaryKeys failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
columns(const char *schema, const char *table, const char *column)
{
	SQLRETURN	rc;
	SQLSMALLINT	ids[] = {1, 2, 3, 4};

	rc = SQLColumns(hstmt, NULL, 0,
					(SQLCHAR *) schema, SQL_NTS,
					(SQLCHAR *) table, SQL_NTS,
					(SQLCHAR *) column, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLColumns failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
statistics(const char *schema, const char *table)
{
	SQLRETURN	rc;
	/* not the cardinality and the pages */
	SQLSMALLINT	ids[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};

	rc = SQLStatistics(hstmt, NULL, 0,
					   (SQLCHAR *) schema, SQL_NTS,
					   (SQLCHAR *) table, SQL_NTS,
					   SQL_INDEX_ALL, SQL_QUICK);
	CHECK_STMT_RESULT(rc, "SQLStatistics failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

static void
foreign_keys(const char *pkschema, const char *pktable,
			 const char *fkschema, const char *fktable)
{
	SQLRETURN	rc;
	SQLSMALLINT	ids[] = {1, 2, 3, 4, 5, 6, 7, 8};

	rc = SQLForeignKeys(hstmt,
						NULL, 0,
						(SQLCHAR *) pkschema, SQL_NTS,
						(SQLCHAR *) pktable, SQL_NTS,
						NULL, 0,
						(SQLCHAR *) fkschema, SQL_NTS,
						(SQLCHAR *) fktable, SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLForeignKeys failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	SQLSMALLINT	ids[] = {1, 2, 3, 4};
	char		user[100], upper_user[100];
	char		sql[500];
	SQLSMALLINT	len;
	int			i;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	/*
	 * "FALLBACK_T" and "FALLBACK_FK" have no key, index or foreign key.
	 * The tables whose names are the lower-case forms of theirs have.
	 */
	exec_sql("DROP TABLE IF EXISTS \"FALLBACK_T\", \"FALLBACK_FK\","
			 " fallback_fk, fallback_t, fallback_ref, fallback_plain,"
			 " fallback_v, fallback_seq");
	exec_sql("DROP VIEW IF EXISTS \"FALLBACK_V\"");
	exec_sql("DROP SEQUENCE IF EXISTS \"FALLBACK_SEQ\"");
	exec_sql("DROP FUNCTION IF EXISTS \"FALLBACK_F\"(), fallback_f(int)");
	exec_sql("DROP SCHEMA IF EXISTS \"FALLBACK_S\", fallback_s CASCADE");
	exec_sql("CREATE TABLE \"FALLBACK_T\" (id int, val text)");
	exec_sql("CREATE TABLE fallback_t (val text PRIMARY KEY, note text)");
	exec_sql("CREATE TABLE \"FALLBACK_FK\" (val text)");
	exec_sql("CREATE TABLE fallback_fk (val text REFERENCES fallback_t)");
	/* only in lower case */
	exec_sql("CREATE TABLE fallback_plain (col int PRIMARY KEY)");
	exec_sql("CREATE TABLE fallback_ref (col int REFERENCES fallback_plain)");
	/* a view, a sequence, a function and a schema with lower-case twins */
	exec_sql("CREATE VIEW \"FALLBACK_V\" AS SELECT 1 AS one");
	exec_sql("CREATE TABLE fallback_v (one int)");
	exec_sql("CREATE SEQUENCE \"FALLBACK_SEQ\"");
	exec_sql("CREATE TABLE fallback_seq (one int)");
	exec_sql("CREATE FUNCTION \"FALLBACK_F\"() RETURNS void"
			 " LANGUAGE sql AS ''");
	exec_sql("CREATE FUNCTION fallback_f(a int) RETURNS int"
			 " LANGUAGE sql AS 'SELECT a'");
	exec_sql("CREATE SCHEMA \"FALLBACK_S\"");
	exec_sql("CREATE SCHEMA fallback_s");
	exec_sql("CREATE TABLE fallback_s.\"FALLBACK_X\" (val text)");
	exec_sql("CREATE TABLE fallback_s.fallback_x (val text, note text)");
	exec_sql("CREATE FUNCTION fallback_s.f() RETURNS int"
			 " LANGUAGE sql AS 'SELECT 1'");

	printf("Check SQLPrimaryKeys for an existing table without a key\n");
	primary_keys("public", "FALLBACK_T");

	printf("Check SQLSpecialColumns for an existing table without a key\n");
	rc = SQLSpecialColumns(hstmt, SQL_BEST_ROWID,
						   NULL, 0,
						   (SQLCHAR *) "public", SQL_NTS,
						   (SQLCHAR *) "FALLBACK_T", SQL_NTS,
						   SQL_SCOPE_SESSION, SQL_NO_NULLS);
	CHECK_STMT_RESULT(rc, "SQLSpecialColumns failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("Check SQLStatistics for an existing table without an index\n");
	statistics("public", "FALLBACK_T");

	printf("Check SQLColumns for an existing table without the column\n");
	columns("public", "FALLBACK_T", "NOTE");

	printf("Check SQLColumnPrivileges for an existing table "
		   "without the column\n");
	rc = SQLColumnPrivileges(hstmt, NULL, 0,
							 (SQLCHAR *) "public", SQL_NTS,
							 (SQLCHAR *) "FALLBACK_T", SQL_NTS,
							 (SQLCHAR *) "NOTE", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLColumnPrivileges failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("Check SQLForeignKeys for an existing table "
		   "without a foreign key\n");
	foreign_keys(NULL, NULL, "public", "FALLBACK_FK");

	printf("Check SQLColumnPrivileges without a schema for a table"
		   " in another schema\n");
	rc = SQLColumnPrivileges(hstmt, NULL, 0, NULL, 0,
							 (SQLCHAR *) "FALLBACK_X", SQL_NTS,
							 (SQLCHAR *) "NOTE", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLColumnPrivileges failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("Check SQLTables for a view when tables are asked for\n");
	rc = SQLTables(hstmt, NULL, 0, (SQLCHAR *) "public", SQL_NTS,
				   (SQLCHAR *) "FALLBACK_V", SQL_NTS,
				   (SQLCHAR *) "TABLE", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLTables failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("Check SQLTables for a schema without tables\n");
	rc = SQLTables(hstmt, NULL, 0, (SQLCHAR *) "FALLBACK_S", SQL_NTS,
				   NULL, 0, NULL, 0);
	CHECK_STMT_RESULT(rc, "SQLTables failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("Check SQLTablePrivileges for a sequence\n");
	rc = SQLTablePrivileges(hstmt, NULL, 0, (SQLCHAR *) "public", SQL_NTS,
							(SQLCHAR *) "FALLBACK_SEQ", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLTablePrivileges failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("Check SQLProcedureColumns for a function without parameters\n");
	rc = SQLProcedureColumns(hstmt, NULL, 0, (SQLCHAR *) "public", SQL_NTS,
							 (SQLCHAR *) "FALLBACK_F", SQL_NTS, NULL, 0);
	CHECK_STMT_RESULT(rc, "SQLProcedureColumns failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("Check SQLProcedures for a schema without functions\n");
	rc = SQLProcedures(hstmt, NULL, 0, (SQLCHAR *) "FALLBACK_S", SQL_NTS,
					   NULL, 0);
	CHECK_STMT_RESULT(rc, "SQLProcedures failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/*
	 * Names that exist only in lower case are found. Only the ANSI entry
	 * points search again in lower case. The Windows driver manager passes
	 * the ANSI calls of this test to the W functions of the Unicode driver,
	 * so these checks run there only with the ANSI driver.
	 */
#ifdef WIN32
	if (!IsAnsi())
		printf("Skipped the upper-case names of lower-case objects, "
			   "the Unicode driver gets W calls on Windows\n");
	else
#endif
	{
		printf("Check SQLPrimaryKeys for upper-case names "
			   "of a lower-case table\n");
		primary_keys("PUBLIC", "FALLBACK_PLAIN");

		printf("Check SQLStatistics for upper-case names "
			   "of a lower-case table\n");
		statistics("PUBLIC", "FALLBACK_PLAIN");

		printf("Check SQLColumns for an upper-case name "
			   "of a lower-case column\n");
		columns("public", "FALLBACK_T", "VAL");

		printf("Check SQLForeignKeys for an upper-case name "
			   "of one of the tables\n");
		foreign_keys("PUBLIC", "FALLBACK_PLAIN", "public", "fallback_ref");
	}

	/*
	 * The search in "public" in place of the schema named after the user.
	 * It needs "public" as the current schema. Give the user a schema of
	 * that name with a table that has no key, in a transaction that is
	 * rolled back, so that the schema and the table go with it.
	 */
	rc = SQLGetInfo(conn, SQL_USER_NAME, user, sizeof(user), &len);
	CHECK_CONN_RESULT(rc, "SQLGetInfo failed", conn);
	for (i = 0; user[i]; i++)
		upper_user[i] = toupper((unsigned char) user[i]);
	upper_user[i] = '\0';

	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_OFF, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);
	snprintf(sql, sizeof(sql), "CREATE SCHEMA \"%s\"", user);
	exec_sql(sql);
	exec_sql("SET search_path = public");

	printf("Check SQLTables for the user's schema without tables\n");
	rc = SQLTables(hstmt, NULL, 0, (SQLCHAR *) user, SQL_NTS,
				   NULL, 0, NULL, 0);
	CHECK_STMT_RESULT(rc, "SQLTables failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	snprintf(sql, sizeof(sql),
			 "CREATE TABLE \"%s\".fallback_t (id int, val text)", user);
	exec_sql(sql);

	printf("Check SQLPrimaryKeys for a table without a key"
		   " in the user's schema\n");
	primary_keys(user, "fallback_t");

	printf("Check SQLColumns for a table without the column"
		   " in the user's schema\n");
	columns(user, "fallback_t", "note");

	printf("Check SQLPrimaryKeys for a table without a key found in public\n");
	primary_keys(upper_user, "FALLBACK_T");

	/* A table that is not in the user's schema is found in public */
	printf("Check SQLPrimaryKeys for a table that is only in public\n");
	primary_keys(user, "fallback_plain");

	printf("Check SQLColumns for a table that is only in public\n");
	columns(user, "fallback_plain", "col");

	/* "public" has the view "FALLBACK_V"; the user's schema has a table */
	printf("Check SQLTables for views in the user's schema\n");
	rc = SQLTables(hstmt, NULL, 0, (SQLCHAR *) user, SQL_NTS,
				   NULL, 0, (SQLCHAR *) "VIEW", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLTables failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	printf("Check SQLTables for a table that is only in public\n");
	rc = SQLTables(hstmt, NULL, 0, (SQLCHAR *) user, SQL_NTS,
				   (SQLCHAR *) "fallback_plain", SQL_NTS, NULL, 0);
	CHECK_STMT_RESULT(rc, "SQLTables failed", hstmt);
	print_result(hstmt);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	/* "public" has a table fallback_seq */
	snprintf(sql, sizeof(sql),
			 "CREATE SEQUENCE \"%s\".fallback_seq", user);
	exec_sql(sql);
	printf("Check SQLTablePrivileges for a sequence in the user's schema\n");
	rc = SQLTablePrivileges(hstmt, NULL, 0, (SQLCHAR *) user, SQL_NTS,
							(SQLCHAR *) "fallback_seq", SQL_NTS);
	CHECK_STMT_RESULT(rc, "SQLTablePrivileges failed", hstmt);
	PRINT_RESULT_SERIES(hstmt, ids);
	rc = SQLFreeStmt(hstmt, SQL_CLOSE);
	CHECK_STMT_RESULT(rc, "SQLFreeStmt failed", hstmt);

	rc = SQLEndTran(SQL_HANDLE_DBC, conn, SQL_ROLLBACK);
	CHECK_CONN_RESULT(rc, "SQLEndTran failed", conn);
	rc = SQLSetConnectAttr(conn, SQL_ATTR_AUTOCOMMIT,
						   (SQLPOINTER) SQL_AUTOCOMMIT_ON, 0);
	CHECK_CONN_RESULT(rc, "SQLSetConnectAttr failed", conn);

	/* Clean up */
	exec_sql("DROP TABLE \"FALLBACK_T\", \"FALLBACK_FK\","
			 " fallback_fk, fallback_t, fallback_ref, fallback_plain,"
			 " fallback_v, fallback_seq");
	exec_sql("DROP VIEW \"FALLBACK_V\"");
	exec_sql("DROP SEQUENCE \"FALLBACK_SEQ\"");
	exec_sql("DROP FUNCTION \"FALLBACK_F\"(), fallback_f(int)");
	exec_sql("DROP SCHEMA \"FALLBACK_S\", fallback_s CASCADE");

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
