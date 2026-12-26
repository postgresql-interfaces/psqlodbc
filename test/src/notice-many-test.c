/*
 * Test the client CPU time that a statement raising many notices takes.
 *
 * The server decides how many notices a statement raises, and the driver
 * keeps the text of all of them for the diagnostics. Adding one notice
 * must take time in proportion to its own length, not to the length of
 * all the text stored. With 40000 notices of 1000 bytes, work in
 * proportion to the stored text is about 8 * 10^11 bytes, which takes
 * several seconds; the linear work takes well under a tenth of a second.
 * The test allows CPU_LIMIT seconds.
 */
#include <stdio.h>
#include <stdlib.h>
#ifndef WIN32
#include <sys/resource.h>
#endif

#include "common.h"

#define NOTICES		40000
#define NOTICE_LEN	1000
#define CPU_LIMIT	10.0

/* user and system CPU seconds of this process */
static double
process_cpu_seconds(void)
{
#ifdef WIN32
	FILETIME	creation, exit_time, kernel, user;
	ULARGE_INTEGER k, u;

	GetProcessTimes(GetCurrentProcess(), &creation, &exit_time,
					&kernel, &user);
	k.LowPart = kernel.dwLowDateTime;
	k.HighPart = kernel.dwHighDateTime;
	u.LowPart = user.dwLowDateTime;
	u.HighPart = user.dwHighDateTime;
	return (double) (k.QuadPart + u.QuadPart) / 1e7;
#else
	struct rusage ru;

	getrusage(RUSAGE_SELF, &ru);
	return ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6 +
		ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6;
#endif
}

int
main(int argc, char **argv)
{
	SQLRETURN	rc;
	HSTMT		hstmt = SQL_NULL_HSTMT;
	char		sql[200];
	double		start, used;

	test_connect();

	rc = SQLAllocHandle(SQL_HANDLE_STMT, conn, &hstmt);
	CHECK_CONN_RESULT(rc, "failed to allocate stmt handle", conn);

	snprintf(sql, sizeof(sql),
			 "DO $$BEGIN FOR i IN 1..%d LOOP"
			 " RAISE NOTICE '%%', repeat('x', %d);"
			 " END LOOP; END$$", NOTICES, NOTICE_LEN);
	start = process_cpu_seconds();
	rc = SQLExecDirect(hstmt, (SQLCHAR *) sql, SQL_NTS);
	used = process_cpu_seconds() - start;
	CHECK_STMT_RESULT(rc, "SQLExecDirect failed", hstmt);
	printf("%d notices of %d bytes: %s\n", NOTICES, NOTICE_LEN,
		   rc == SQL_SUCCESS_WITH_INFO ? "SQL_SUCCESS_WITH_INFO" :
		   "SQL_SUCCESS");
	if (used <= CPU_LIMIT)
		printf("client CPU time within %.1f s\n", CPU_LIMIT);
	else
		printf("client CPU time %.2f s, over %.1f s\n", used, CPU_LIMIT);

	rc = SQLFreeHandle(SQL_HANDLE_STMT, hstmt);
	CHECK_STMT_RESULT(rc, "SQLFreeHandle failed", hstmt);

	test_disconnect();

	return 0;
}
