/*-------
 * Module:			win_logfile.h
 *
 * Description:		Opens a log file on Windows so that only its owner, SYSTEM
 *					and Administrators can read it.  Included by mylog.c and
 *					pgxalib.cpp, which keep their own logs.
 *
 * Comments:		See "readme.txt" for copyright and license information.
 *-------
 */
#ifndef	__WIN_LOGFILE_H__
#define	__WIN_LOGFILE_H__

#ifdef	WIN32
#include <windows.h>
#include <winternl.h>
#include <sddl.h>
#include <aclapi.h>
#include <io.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>

#pragma comment(lib, "advapi32")
#pragma comment(lib, "ntdll")

/* from <ntstatus.h>, which cannot simply be included after <windows.h> */
#ifndef	STATUS_OPLOCK_BREAK_IN_PROGRESS
#define	STATUS_OPLOCK_BREAK_IN_PROGRESS	((NTSTATUS) 0x00000108L)
#endif
/* from <winerror.h>, for SDKs that lack it */
#ifndef	ERROR_OPLOCK_BREAK_IN_PROGRESS
#define	ERROR_OPLOCK_BREAK_IN_PROGRESS	742L
#endif

/*
 * ntdll exports RtlDosPathNameToNtPathName_U(), but the SDK documents it
 * nowhere, and the headers that declare it do not agree on the types of
 * its arguments, so it is looked up by name.
 */
typedef BOOLEAN (NTAPI *win_logfile_nt_path_fn) (PCWSTR dos_name,
		PUNICODE_STRING nt_name, PWSTR *file_part, PVOID reserved);

/*
 * A protected DACL: no entry is inherited from the directory, and only
 * the file's owner, SYSTEM and Administrators have access.
 */
#define	WIN_LOGFILE_SDDL	"D:P(A;;FA;;;OW)(A;;FA;;;SY)(A;;FA;;;BA)"

/*
 * Is sid the user or the default owner of the token this process runs as?
 * An elevated process creates its files with the Administrators group as
 * their owner, so without the default owner it would refuse its own log
 * file the next time it opened it.  A token this thread impersonates does
 * not count: win_logfile_fopen() opens the file as the process.
 */
static BOOL
win_logfile_is_mine(PSID sid)
{
	HANDLE	token;
	BYTE	buf[256];
	DWORD	len;
	BOOL	mine = FALSE;

	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
		return FALSE;
	if (GetTokenInformation(token, TokenUser, buf, sizeof(buf), &len) &&
		EqualSid(sid, ((TOKEN_USER *) buf)->User.Sid))
		mine = TRUE;
	else if (GetTokenInformation(token, TokenOwner, buf, sizeof(buf), &len) &&
		EqualSid(sid, ((TOKEN_OWNER *) buf)->Owner))
		mine = TRUE;
	CloseHandle(token);
	return mine;
}

/*
 * Stop impersonating, if this thread does.  *client receives the token to
 * hand to win_logfile_impersonate() afterwards, or NULL if the thread does
 * not have one.  Returns FALSE if the thread keeps impersonating.
 */
static BOOL
win_logfile_revert(HANDLE *client)
{
	*client = NULL;
	if (!OpenThreadToken(GetCurrentThread(), TOKEN_IMPERSONATE, TRUE, client))
	{
		*client = NULL;
		if (ERROR_NO_TOKEN == GetLastError())
			return TRUE;
		/*
		 * The first call checks access to the token as the process
		 * (OpenAsSelf is TRUE).  The token can refuse the process and
		 * allow the client, so try again as the client.
		 */
		if (!OpenThreadToken(GetCurrentThread(), TOKEN_IMPERSONATE, FALSE,
							 client))
		{
			*client = NULL;
			return FALSE;
		}
	}
	if (RevertToSelf())
		return TRUE;
	CloseHandle(*client);
	*client = NULL;
	return FALSE;
}

/*
 * Go back to impersonating the client that win_logfile_revert() found.  The
 * thread held this token when win_logfile_revert() ran, so this is not
 * expected to fail.  If it failed, the application would continue to serve
 * its client with the rights of the process, so the process is aborted.
 */
static void
win_logfile_impersonate(HANDLE client)
{
	if (NULL == client)
		return;
	if (!SetThreadToken(NULL, client))
		abort();
	CloseHandle(client);
}

/*
 * Does dacl give access only to trustees of ours, the DACL of
 * WIN_LOGFILE_SDDL?  A file without a DACL is open to everyone.
 */
static BOOL
win_logfile_is_private(PACL dacl, PACL ours)
{
	ACCESS_ALLOWED_ACE	*ace, *our_ace;
	DWORD	i, j;

	if (NULL == dacl || NULL == ours)
		return FALSE;
	for (i = 0; i < dacl->AceCount; i++)
	{
		if (!GetAce(dacl, i, (LPVOID *) &ace) ||
			ACCESS_ALLOWED_ACE_TYPE != ace->Header.AceType)
			return FALSE;
		for (j = 0; j < ours->AceCount; j++)
		{
			if (GetAce(ours, j, (LPVOID *) &our_ace) &&
				EqualSid((PSID) &ace->SidStart, (PSID) &our_ace->SidStart))
				break;
		}
		if (j >= ours->AceCount)
			return FALSE;
	}
	return TRUE;
}

/*
 * Open or create a file the way CreateFileA() does with OPEN_ALWAYS, but
 * without waiting for an oplock.  Another user who can create the file first
 * can hold an oplock on it.  An open that breaks an oplock waits until the
 * holder releases it, and the holder decides when that is.  NtCreateFile()
 * with FILE_COMPLETE_IF_OPLOCKED does not wait: it returns immediately with
 * the success code STATUS_OPLOCK_BREAK_IN_PROGRESS.  Refuse such a file, as
 * the POSIX code refuses one it would have to wait for (O_NONBLOCK).
 * Returns INVALID_HANDLE_VALUE on failure, else sets *existed.
 */
static HANDLE
win_logfile_open(const char *filename, PSECURITY_DESCRIPTOR sd, BOOL *existed)
{
	WCHAR	wname[MAX_PATH];
	UNICODE_STRING	ntname;
	OBJECT_ATTRIBUTES	attr;
	IO_STATUS_BLOCK	iosb;
	HANDLE	h = INVALID_HANDLE_VALUE;
	NTSTATUS	status;
	win_logfile_nt_path_fn	nt_path = NULL;
	HMODULE	ntdll = GetModuleHandleA("ntdll.dll");

	if (NULL != ntdll)
		nt_path = (win_logfile_nt_path_fn) GetProcAddress(ntdll,
									"RtlDosPathNameToNtPathName_U");
	if (NULL == nt_path)
		return INVALID_HANDLE_VALUE;
	if (!MultiByteToWideChar(AreFileApisANSI() ? CP_ACP : CP_OEMCP, 0,
							 filename, -1, wname, MAX_PATH))
		return INVALID_HANDLE_VALUE;
	if (!nt_path(wname, &ntname, NULL, NULL))
	{
		SetLastError(ERROR_PATH_NOT_FOUND);
		return INVALID_HANDLE_VALUE;
	}
	InitializeObjectAttributes(&attr, &ntname, OBJ_CASE_INSENSITIVE, NULL,
							   sd);
	/*
	 * CreateFile() adds FILE_READ_ATTRIBUTES and SYNCHRONIZE to the access
	 * rights, and FILE_SYNCHRONOUS_IO_NONALERT and FILE_NON_DIRECTORY_FILE
	 * to the options.
	 */
	status = NtCreateFile(&h, GENERIC_WRITE | READ_CONTROL |
						  FILE_READ_ATTRIBUTES | SYNCHRONIZE, &attr, &iosb,
						  NULL, FILE_ATTRIBUTE_NORMAL,
						  FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN_IF,
						  FILE_SYNCHRONOUS_IO_NONALERT |
						  FILE_NON_DIRECTORY_FILE | FILE_OPEN_REPARSE_POINT |
						  FILE_COMPLETE_IF_OPLOCKED, NULL, 0);
	RtlFreeUnicodeString(&ntname);
	if (status < 0)
	{
		SetLastError(RtlNtStatusToDosError(status));
		return INVALID_HANDLE_VALUE;
	}
	if (STATUS_OPLOCK_BREAK_IN_PROGRESS == status)
	{
		CloseHandle(h);
		SetLastError(ERROR_OPLOCK_BREAK_IN_PROGRESS);
		return INVALID_HANDLE_VALUE;
	}
	*existed = (FILE_CREATED != iosb.Information);
	return h;
}

/*
 * Open a log file for appending.  The default log folder is the root of
 * drive C:.  A file that a service or an elevated process creates there
 * inherits an ACL that lets every local user read and modify it, so create
 * the file with WIN_LOGFILE_SDDL.  Like the POSIX code, refuse a reparse
 * point, a folder and a file with a second hard link.  Use an existing file
 * only if win_logfile_is_mine() is true for its owner and
 * win_logfile_is_private() is true for its DACL.  A file that others can
 * open can be a file of this user that another user opened and then moved
 * to the path.  Setting its DACL does not close that handle, and the other
 * user reads the log through it.
 * The callers keep the file open for all threads of the process.  So the
 * file is opened as the process even when this thread impersonates a client
 * of a service.  Opened as the client, the file would belong to that client
 * and hold the log of the other clients too.  The file name is predictable,
 * so another user can create the file first and hold an oplock on it:
 * win_logfile_open() does not wait for one.
 * Returns NULL on failure.
 */
static FILE *
win_logfile_fopen(const char *filename)
{
	PSECURITY_DESCRIPTOR	sd = NULL;
	PACL	dacl = NULL;
	BOOL	present = FALSE, defaulted = FALSE, existed = FALSE;
	BY_HANDLE_FILE_INFORMATION	info;
	HANDLE	h, client = NULL;
	FILE	*fp = NULL;
	int		fd;
	DWORD	err;

	if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
			WIN_LOGFILE_SDDL, SDDL_REVISION_1, &sd, NULL))
		return NULL;
	if (!win_logfile_revert(&client))
		goto cleanup;
	h = win_logfile_open(filename, sd, &existed);
	if (INVALID_HANDLE_VALUE == h)
		goto cleanup;
	/* another hard link could lead to any file of this user's */
	if (!GetFileInformationByHandle(h, &info) ||
		0 != (info.dwFileAttributes &
			  (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
		1 != info.nNumberOfLinks)
		goto close_handle;
	if (existed)
	{
		PSID	owner = NULL;
		PACL	fdacl = NULL;
		PSECURITY_DESCRIPTOR	fsd = NULL;
		BOOL	ok;

		/* owner and fdacl point into fsd */
		ok = (ERROR_SUCCESS == GetSecurityInfo(h, SE_FILE_OBJECT,
											   OWNER_SECURITY_INFORMATION |
											   DACL_SECURITY_INFORMATION,
											   &owner, NULL, &fdacl, NULL,
											   &fsd) &&
			  NULL != owner && win_logfile_is_mine(owner) &&
			  GetSecurityDescriptorDacl(sd, &present, &dacl,
										&defaulted) && present &&
			  win_logfile_is_private(fdacl, dacl));
		if (fsd)
			LocalFree(fsd);
		if (!ok)
			goto close_handle;
	}
	if (fd = _open_osfhandle((intptr_t) h, _O_APPEND | _O_BINARY), fd < 0)
		goto close_handle;
	/* fd owns the handle from here on, and closing fd closes it */
	if (fp = _fdopen(fd, "ab"), NULL == fp)
		_close(fd);
	goto cleanup;

close_handle:
	CloseHandle(h);
cleanup:
	/* the caller reports the error of a failed open */
	err = GetLastError();
	win_logfile_impersonate(client);
	LocalFree(sd);
	SetLastError(err);
	return fp;
}
#endif /* WIN32 */

#endif /* __WIN_LOGFILE_H__ */
