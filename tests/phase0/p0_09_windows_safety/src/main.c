#ifndef _CRT_SECURE_NO_WARNINGS
#  define _CRT_SECURE_NO_WARNINGS
#endif
#ifndef _WIN32_WINNT
#  define _WIN32_WINNT 0x0601
#endif
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <winioctl.h>

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * P0-09: Windows File Operations, UTF-16, \\?\ Long Paths, Reserved Names,
 * Trailing Space/Dot, Unprivileged Directory Junction (Reparse Point),
 * MoveFileExW File Sharing Lock (ERROR_SHARING_VIOLATION), and Real NTFS Probing
 *
 * Build on Windows with LLVM Clang:
 *   clang -std=c11 -Wall -Wextra -Wpedantic -Werror main.c -lkernel32 -o p0_09_windows_safety.exe
 * Or clang-cl / MSVC:
 *   clang-cl /std:c11 /W4 /WX main.c kernel32.lib /Fe:p0_09_windows_safety.exe
 */

#ifndef IO_REPARSE_TAG_MOUNT_POINT
#  define IO_REPARSE_TAG_MOUNT_POINT 0xA0000003UL
#endif

#ifndef FSCTL_SET_REPARSE_POINT
#  define FSCTL_SET_REPARSE_POINT CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 41, METHOD_BUFFERED, FILE_SPECIAL_ACCESS)
#endif

/* Standard Win32 Mount Point (Junction) Reparse Buffer (no WDK ntifs.h dependency) */
typedef struct arcx_mount_point_reparse {
    DWORD ReparseTag;
    WORD ReparseDataLength;
    WORD Reserved;
    WORD SubstituteNameOffset;
    WORD SubstituteNameLength;
    WORD PrintNameOffset;
    WORD PrintNameLength;
    WCHAR PathBuffer[1024];
} arcx_mount_point_reparse_t;

typedef enum arcx_win_status {
    WST_OK = 0,
    WST_ERR_INVALID_UTF8 = -1,
    WST_ERR_INVALID_PATH = -2,
    WST_ERR_TRAVERSAL = -3,
    WST_ERR_DRIVE_OR_UNC = -4,
    WST_ERR_RESERVED_NAME = -5,
    WST_ERR_TRAILING_SPACE_DOT = -6,
    WST_ERR_ILLEGAL_CHAR = -7,
    WST_ERR_REPARSE_POINT = -8,
    WST_ERR_SHARING_VIOLATION = -9,
    WST_ERR_CONFLICT = -10,
    WST_ERR_IO = -11
} arcx_win_status_t;

static const char *wst_str(arcx_win_status_t s) {
    switch (s) {
        case WST_OK: return "OK";
        case WST_ERR_INVALID_UTF8: return "ERR_INVALID_UTF8";
        case WST_ERR_INVALID_PATH: return "ERR_INVALID_PATH";
        case WST_ERR_TRAVERSAL: return "ERR_TRAVERSAL";
        case WST_ERR_DRIVE_OR_UNC: return "ERR_DRIVE_OR_UNC";
        case WST_ERR_RESERVED_NAME: return "ERR_RESERVED_NAME";
        case WST_ERR_TRAILING_SPACE_DOT: return "ERR_TRAILING_SPACE_DOT";
        case WST_ERR_ILLEGAL_CHAR: return "ERR_ILLEGAL_CHAR";
        case WST_ERR_REPARSE_POINT: return "ERR_REPARSE_POINT";
        case WST_ERR_SHARING_VIOLATION: return "ERR_SHARING_VIOLATION";
        case WST_ERR_CONFLICT: return "ERR_CONFLICT";
        case WST_ERR_IO: return "ERR_IO";
        default: return "ERR_UNKNOWN";
    }
}

/* 1. Strict UTF-8 -> UTF-16LE (MB_ERR_INVALID_CHARS) */
static arcx_win_status_t strict_utf8_to_utf16(const char *utf8, size_t byte_len,
                                              WCHAR **out_w, DWORD *out_err) {
    *out_w = NULL;
    if (out_err) *out_err = 0;
    if (!utf8 || byte_len == 0 || memchr(utf8, '\0', byte_len) != NULL) {
        return WST_ERR_INVALID_PATH;
    }
    int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, (int)byte_len, NULL, 0);
    if (needed <= 0) {
        if (out_err) *out_err = GetLastError();
        return WST_ERR_INVALID_UTF8;
    }
    WCHAR *wbuf = (WCHAR *)calloc((size_t)needed + 1u, sizeof(WCHAR));
    if (!wbuf) return WST_ERR_IO;
    int written = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, (int)byte_len, wbuf, needed);
    if (written <= 0) {
        if (out_err) *out_err = GetLastError();
        free(wbuf);
        return WST_ERR_INVALID_UTF8;
    }
    wbuf[written] = L'\0';
    *out_w = wbuf;
    return WST_OK;
}

static int is_win_reserved_w(const WCHAR *comp, size_t len) {
    size_t stem_len = len;
    for (size_t i = 0; i < len; i++) {
        if (comp[i] == L'.') {
            stem_len = i;
            break;
        }
    }
    if (stem_len < 3 || stem_len > 4) return 0;
    char u[5] = {0};
    for (size_t i = 0; i < stem_len; i++) {
        if (comp[i] > 0x7Fu) return 0;
        u[i] = (char)toupper((int)(unsigned char)comp[i]);
    }
    if (strcmp(u, "CON") == 0 || strcmp(u, "PRN") == 0 ||
        strcmp(u, "AUX") == 0 || strcmp(u, "NUL") == 0) {
        return 1;
    }
    if ((strncmp(u, "COM", 3) == 0 || strncmp(u, "LPT", 3) == 0) &&
        stem_len == 4 && u[3] >= '1' && u[3] <= '9') {
        return 1;
    }
    return 0;
}

/* 2. Win32 safe relative path parser */
static arcx_win_status_t validate_win_rel_path(const char *utf8, size_t len, WCHAR **out_norm_w) {
    *out_norm_w = NULL;
    WCHAR *w = NULL;
    arcx_win_status_t st = strict_utf8_to_utf16(utf8, len, &w, NULL);
    if (st != WST_OK) return st;

    size_t wlen = wcslen(w);
    if (wlen == 0) {
        free(w);
        return WST_ERR_INVALID_PATH;
    }
    /* Reject leading / or \ (including UNC \\server\share, \\?\, \\.\) */
    if (w[0] == L'/' || w[0] == L'\\') {
        free(w);
        return WST_ERR_DRIVE_OR_UNC;
    }
    /* Reject drive letter C: */
    if (wlen >= 2 && ((w[0] >= L'A' && w[0] <= L'Z') || (w[0] >= L'a' && w[0] <= L'z')) && w[1] == L':') {
        free(w);
        return WST_ERR_DRIVE_OR_UNC;
    }
    /* Reject backslash separator ambiguity in strict archive path mode */
    for (size_t k = 0; k < wlen; k++) {
        if (w[k] == L'\\') {
            free(w);
            return WST_ERR_TRAVERSAL;
        }
    }

    size_t i = 0;
    while (i < wlen) {
        while (i < wlen && w[i] == L'/') i++;
        if (i >= wlen) break;
        size_t start = i;
        while (i < wlen && w[i] != L'/') i++;
        size_t clen = i - start;
        const WCHAR *cp = w + start;

        if (clen == 1 && cp[0] == L'.') {
            free(w);
            return WST_ERR_INVALID_PATH;
        }
        if (clen == 2 && cp[0] == L'.' && cp[1] == L'.') {
            free(w);
            return WST_ERR_TRAVERSAL;
        }
        if (cp[clen - 1] == L' ' || cp[clen - 1] == L'.') {
            free(w);
            return WST_ERR_TRAILING_SPACE_DOT;
        }
        for (size_t j = 0; j < clen; j++) {
            WCHAR c = cp[j];
            if (c < 0x20u || c == L'<' || c == L'>' || c == L':' ||
                c == L'"' || c == L'\\' || c == L'|' || c == L'?' || c == L'*') {
                free(w);
                return WST_ERR_ILLEGAL_CHAR;
            }
        }
        if (is_win_reserved_w(cp, clen)) {
            free(w);
            return WST_ERR_RESERVED_NAME;
        }
    }

    /* Convert / to \ for Win32 API consumption */
    for (size_t k = 0; k < wlen; k++) {
        if (w[k] == L'/') w[k] = L'\\';
    }
    *out_norm_w = w;
    return WST_OK;
}

/* Build \\?\<abs_root>\<rel> wide path cleanly */
static WCHAR *join_long_prefix_w(const WCHAR *abs_root, const WCHAR *rel) {
    size_t rlen = wcslen(abs_root);
    size_t l_len = rel ? wcslen(rel) : 0;
    int has_prefix = (wcsncmp(abs_root, L"\\\\?\\", 4) == 0);
    size_t cap = (has_prefix ? 0u : 4u) + rlen + 1u + l_len + 2u;
    WCHAR *out = (WCHAR *)calloc(cap, sizeof(WCHAR));
    if (!out) return NULL;
    if (has_prefix) {
        swprintf(out, cap, L"%ls", abs_root);
    } else {
        swprintf(out, cap, L"\\\\?\\%ls", abs_root);
    }
    if (rel && l_len > 0) {
        size_t cur = wcslen(out);
        if (cur > 0 && out[cur - 1] != L'\\') {
            wcscat(out, L"\\");
        }
        wcscat(out, rel);
    }
    return out;
}

/* Check single directory step for reparse point without traversing */
static arcx_win_status_t check_dir_no_reparse(const WCHAR *full_dir_w) {
    DWORD attrs = GetFileAttributesW(full_dir_w);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return WST_OK;
        return WST_ERR_IO;
    }
    if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
        return WST_ERR_REPARSE_POINT;
    }
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return WST_ERR_CONFLICT;
    }
    /* Double-check open handle directly with FILE_FLAG_OPEN_REPARSE_POINT */
    HANDLE h = CreateFileW(
        full_dir_w,
        FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        NULL
    );
    if (h == INVALID_HANDLE_VALUE) return WST_ERR_IO;
    FILE_ATTRIBUTE_TAG_INFO tag_info;
    memset(&tag_info, 0, sizeof(tag_info));
    arcx_win_status_t rc = WST_OK;
    if (GetFileInformationByHandleEx(h, FileAttributeTagInfo, &tag_info, sizeof(tag_info))) {
        if (tag_info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            rc = WST_ERR_REPARSE_POINT;
        }
    }
    CloseHandle(h);
    return rc;
}

/* Safe step-by-step directory + CREATE_NEW extraction under \\?\<sandbox_root> */
static arcx_win_status_t win_safe_extract_file(const WCHAR *root_long_w,
                                               const char *utf8_rel,
                                               const char *data, size_t data_len) {
    WCHAR *rel_w = NULL;
    arcx_win_status_t st = validate_win_rel_path(utf8_rel, strlen(utf8_rel), &rel_w);
    if (st != WST_OK) return st;

    size_t rlen = wcslen(rel_w);
    size_t base_len = wcslen(root_long_w);
    WCHAR *cur_path = (WCHAR *)calloc(base_len + rlen + 4u, sizeof(WCHAR));
    if (!cur_path) {
        free(rel_w);
        return WST_ERR_IO;
    }
    wcscpy(cur_path, root_long_w);

    size_t i = 0;
    while (i < rlen) {
        size_t start = i;
        while (i < rlen && rel_w[i] != L'\\') i++;
        size_t clen = i - start;
        int is_leaf = (i >= rlen);

        wcscat(cur_path, L"\\");
        wcsncat(cur_path, rel_w + start, clen);

        if (!is_leaf) {
            st = check_dir_no_reparse(cur_path);
            if (st != WST_OK) {
                free(cur_path);
                free(rel_w);
                return st;
            }
            if (!CreateDirectoryW(cur_path, NULL)) {
                DWORD err = GetLastError();
                if (err != ERROR_ALREADY_EXISTS) {
                    free(cur_path);
                    free(rel_w);
                    return WST_ERR_IO;
                }
                st = check_dir_no_reparse(cur_path);
                if (st != WST_OK) {
                    free(cur_path);
                    free(rel_w);
                    return st;
                }
            }
            i++; /* skip '\' */
        } else {
            /* Leaf: verify not existing / not reparse point, open with CREATE_NEW */
            DWORD lattrs = GetFileAttributesW(cur_path);
            if (lattrs != INVALID_FILE_ATTRIBUTES) {
                st = (lattrs & FILE_ATTRIBUTE_REPARSE_POINT) ? WST_ERR_REPARSE_POINT : WST_ERR_CONFLICT;
                free(cur_path);
                free(rel_w);
                return st;
            }
            HANDLE hf = CreateFileW(
                cur_path,
                GENERIC_WRITE,
                0,
                NULL,
                CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
                NULL
            );
            if (hf == INVALID_HANDLE_VALUE) {
                DWORD err = GetLastError();
                free(cur_path);
                free(rel_w);
                return (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS)
                           ? WST_ERR_CONFLICT
                           : WST_ERR_IO;
            }
            DWORD written = 0;
            BOOL ok = WriteFile(hf, data, (DWORD)data_len, &written, NULL);
            CloseHandle(hf);
            free(cur_path);
            free(rel_w);
            return (ok && written == (DWORD)data_len) ? WST_OK : WST_ERR_IO;
        }
    }
    free(cur_path);
    free(rel_w);
    return WST_ERR_INVALID_PATH;
}

/* Non-recursive iterative heap-stack directory tree deletion supporting \\?\ paths > 260 chars */
typedef struct dir_frame {
    WCHAR *path;
    HANDLE hFind;
    int first_done;
} dir_frame_t;

static int win_rm_tree_non_recursive(const WCHAR *root_long_w) {
    size_t cap = 32;
    size_t sp = 0;
    dir_frame_t *stk = (dir_frame_t *)calloc(cap, sizeof(dir_frame_t));
    if (!stk) return -1;

    stk[sp].path = _wcsdup(root_long_w);
    stk[sp].hFind = INVALID_HANDLE_VALUE;
    stk[sp].first_done = 0;
    sp++;

    int rc = 0;
    while (sp > 0) {
        dir_frame_t *top = &stk[sp - 1];
        WIN32_FIND_DATAW ffd;
        BOOL has_next = FALSE;
        if (top->hFind == INVALID_HANDLE_VALUE) {
            size_t plen = wcslen(top->path);
            WCHAR *pattern = (WCHAR *)calloc(plen + 4u, sizeof(WCHAR));
            swprintf(pattern, plen + 4u, L"%ls\\*", top->path);
            top->hFind = FindFirstFileW(pattern, &ffd);
            free(pattern);
            has_next = (top->hFind != INVALID_HANDLE_VALUE);
        } else {
            has_next = FindNextFileW(top->hFind, &ffd);
        }

        if (!has_next) {
            if (top->hFind != INVALID_HANDLE_VALUE) FindClose(top->hFind);
            if (!RemoveDirectoryW(top->path)) rc = -1;
            free(top->path);
            sp--;
            continue;
        }
        if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) {
            continue;
        }

        size_t clen = wcslen(top->path) + wcslen(ffd.cFileName) + 3u;
        WCHAR *child = (WCHAR *)calloc(clen, sizeof(WCHAR));
        swprintf(child, clen, L"%ls\\%ls", top->path, ffd.cFileName);

        if (ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            /* Reparse point directory / mount point: remove link itself WITHOUT descending! */
            if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (!RemoveDirectoryW(child)) rc = -1;
            } else {
                if (!DeleteFileW(child)) rc = -1;
            }
            free(child);
        } else if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (sp == cap) {
                cap *= 2u;
                dir_frame_t *tmp = (dir_frame_t *)realloc(stk, cap * sizeof(dir_frame_t));
                if (!tmp) {
                    free(child);
                    rc = -1;
                    break;
                }
                stk = tmp;
            }
            stk[sp].path = child;
            stk[sp].hFind = INVALID_HANDLE_VALUE;
            stk[sp].first_done = 0;
            sp++;
        } else {
            if (!DeleteFileW(child)) rc = -1;
            free(child);
        }
    }
    free(stk);
    return rc;
}

/* Fallback helper: create junction via cmd.exe /c mklink /J (strips \\?\ prefix) */
static int create_ntfs_junction_mklink(const WCHAR *link_dir_w, const WCHAR *target_abs_w, DWORD *out_err) {
    const WCHAR *clean_l = (wcsncmp(link_dir_w, L"\\\\?\\", 4) == 0) ? (link_dir_w + 4) : link_dir_w;
    const WCHAR *clean_t = (wcsncmp(target_abs_w, L"\\\\?\\", 4) == 0) ? (target_abs_w + 4) : target_abs_w;

    WCHAR cmdline[2048];
    if (swprintf(cmdline, 2048, L"cmd.exe /c mklink /J \"%ls\" \"%ls\"", clean_l, clean_t) < 0) {
        if (out_err) *out_err = ERROR_INSUFFICIENT_BUFFER;
        return -1;
    }

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);

    if (!CreateProcessW(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        if (out_err) *out_err = GetLastError();
        return -1;
    }

    WaitForSingleObject(pi.hProcess, 10000);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    DWORD attrs = GetFileAttributesW(link_dir_w);
    if (exit_code == 0 && attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        if (out_err) *out_err = 0;
        return 0;
    }
    if (out_err) *out_err = exit_code;
    return -1;
}

/* Create unprivileged NTFS Directory Junction (link_dir -> target_abs_no_prefix) */
static int create_ntfs_junction(const WCHAR *link_dir_w, const WCHAR *target_abs_w,
                                DWORD *out_err, const char **out_method) {
    if (out_method) *out_method = "FSCTL_SET_REPARSE_POINT";
    if (!CreateDirectoryW(link_dir_w, NULL)) {
        if (GetLastError() != ERROR_ALREADY_EXISTS) {
            if (out_err) *out_err = GetLastError();
            if (out_method) *out_method = "CreateDirectoryW";
            return -1;
        }
    }
    HANDLE h = CreateFileW(
        link_dir_w,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        NULL
    );
    if (h == INVALID_HANDLE_VALUE) {
        DWORD cf_err = GetLastError();
        RemoveDirectoryW(link_dir_w);
        if (create_ntfs_junction_mklink(link_dir_w, target_abs_w, out_err) == 0) {
            if (out_method) *out_method = "mklink_J_fallback";
            return 0;
        }
        if (out_err) *out_err = cf_err;
        if (out_method) *out_method = "CreateFileW";
        return -1;
    }

    /* Strip \\?\ if present before building \??\ NT path for Mount Point target */
    const WCHAR *clean_t = target_abs_w;
    if (wcsncmp(clean_t, L"\\\\?\\", 4) == 0) clean_t += 4;

    WCHAR subst[512];
    swprintf(subst, 512, L"\\??\\%ls", clean_t);
    size_t slen_bytes = wcslen(subst) * sizeof(WCHAR);
    size_t plen_bytes = wcslen(clean_t) * sizeof(WCHAR);

    arcx_mount_point_reparse_t rbuf;
    memset(&rbuf, 0, sizeof(rbuf));
    rbuf.ReparseTag = IO_REPARSE_TAG_MOUNT_POINT;
    rbuf.SubstituteNameOffset = 0;
    rbuf.SubstituteNameLength = (WORD)slen_bytes;
    rbuf.PrintNameOffset = (WORD)(slen_bytes + sizeof(WCHAR));
    rbuf.PrintNameLength = (WORD)plen_bytes;
    rbuf.ReparseDataLength = (WORD)(8u + slen_bytes + sizeof(WCHAR) + plen_bytes + sizeof(WCHAR));

    memcpy((uint8_t *)rbuf.PathBuffer, subst, slen_bytes + sizeof(WCHAR));
    memcpy((uint8_t *)rbuf.PathBuffer + rbuf.PrintNameOffset, clean_t, plen_bytes + sizeof(WCHAR));

    DWORD bytes_ret = 0;
    BOOL ok = DeviceIoControl(
        h,
        FSCTL_SET_REPARSE_POINT,
        &rbuf,
        (DWORD)(8u + rbuf.ReparseDataLength),
        NULL,
        0,
        &bytes_ret,
        NULL
    );
    DWORD ioctl_err = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (ok) {
        if (out_err) *out_err = 0;
        return 0;
    }

    /* Clean up empty directory before trying cmd.exe /c mklink /J fallback */
    RemoveDirectoryW(link_dir_w);
    DWORD mk_err = 0;
    if (create_ntfs_junction_mklink(link_dir_w, target_abs_w, &mk_err) == 0) {
        if (out_err) *out_err = ioctl_err;
        if (out_method) *out_method = "mklink_J_fallback";
        return 0;
    }
    if (out_err) *out_err = ioctl_err;
    if (out_method) *out_method = "DeviceIoControl_and_mklink_failed";
    return -1;
}

int main(void) {
    printf("=== P0-09: Windows NTFS, UTF-16, \\\\?\\ Long Path, Junction & File-Lock Validation ===\n");

    WCHAR cwd_w[MAX_PATH];
    DWORD cwd_len = GetCurrentDirectoryW(MAX_PATH, cwd_w);
    if (cwd_len == 0 || cwd_len >= MAX_PATH) {
        fprintf(stderr, "GetCurrentDirectoryW failed (%lu)\n", (unsigned long)GetLastError());
        return 1;
    }
    char cwd_u8[1024] = {0};
    WideCharToMultiByte(CP_UTF8, 0, cwd_w, -1, cwd_u8, sizeof(cwd_u8), NULL, NULL);
    printf("Working Directory (NTFS check): %s\n", cwd_u8);

    WCHAR sandbox_name[64];
    swprintf(sandbox_name, 64, L"arcx_p0_09_sbox_%lu", (unsigned long)GetCurrentProcessId());
    WCHAR *sbox_long = join_long_prefix_w(cwd_w, sandbox_name);
    if (!CreateDirectoryW(sbox_long, NULL)) {
        fprintf(stderr, "Failed to create sandbox (%lu)\n", (unsigned long)GetLastError());
        free(sbox_long);
        return 1;
    }

    /* Section 1: MultiByteToWideChar MB_ERR_INVALID_CHARS */
    printf("\n=== 1. Strict UTF-8 -> UTF-16LE (MB_ERR_INVALID_CHARS) ===\n");
    const struct {
        const char *label;
        const char *bytes;
        size_t len;
    } u8_cases[] = {
        {"valid_ascii",      "dir/hello.txt", 13},
        {"valid_zh_emoji",   "dir/\xE4\xB8\xAD\xE6\x96\x87_\xF0\x9F\x9A\x80" ".txt", 19},
        {"invalid_fffe",     "bad_\xFF\xFE" ".bin", 10},
        {"truncated_utf8",   "bad_\xE4\xB8" ".txt", 10},
        {"surrogate_ed_a0",  "bad_\xED\xA0\x80" ".txt", 11},
    };
    for (size_t i = 0; i < sizeof(u8_cases) / sizeof(u8_cases[0]); i++) {
        WCHAR *tmp = NULL;
        DWORD err = 0;
        arcx_win_status_t st = strict_utf8_to_utf16(u8_cases[i].bytes, u8_cases[i].len, &tmp, &err);
        printf("  %-18s | status=%-16s | win_err=%lu\n",
               u8_cases[i].label, wst_str(st), (unsigned long)err);
        free(tmp);
    }

    /* Section 2: Path Validation Matrix */
    printf("\n=== 2. Windows Path Security Validator ===\n");
    const char *sec_paths[] = {
        "C:\\Windows\\System32\\evil.txt",
        "\\\\server\\share\\unc.txt",
        "\\\\?\\C:\\dev\\raw.txt",
        "a\\..\\escape.txt",
        "../outside.txt",
        "CON",
        "sub/nul.tar.gz",
        "sub/COM1.txt",
        "sub/evil ",
        "sub/evil.",
        "sub/a:b.txt",
        "sub/ok_\xE4\xB8\xAD\xE6\x96\x87.txt"
    };
    for (size_t i = 0; i < sizeof(sec_paths) / sizeof(sec_paths[0]); i++) {
        WCHAR *nw = NULL;
        arcx_win_status_t st = validate_win_rel_path(sec_paths[i], strlen(sec_paths[i]), &nw);
        printf("  case_%02zu | status=%-24s | path=%s\n", i + 1, wst_str(st), sec_paths[i]);
        free(nw);
    }

    /* Section 3: Long Path (> 320 wchar_t) via \\?\ + non-recursive cleanup */
    printf("\n=== 3. \\\\?\\ Long Path (>320 UTF-16 code units) & Non-Recursive Cleanup ===\n");
    char deep_rel[1024] = {0};
    for (int d = 0; d < 65; d++) {
        char seg[16];
        snprintf(seg, sizeof(seg), "d%02d/", d);
        strcat(deep_rel, seg);
    }
    strcat(deep_rel, "deep_long_leaf_filename_verification.txt");

    WCHAR *deep_test_full = join_long_prefix_w(sbox_long, L"deep_root");
    CreateDirectoryW(deep_test_full, NULL);
    size_t full_wlen = wcslen(deep_test_full) + 1u + strlen(deep_rel);

    arcx_win_status_t l_st = win_safe_extract_file(deep_test_full, deep_rel, "long_ok", 7);
    int clean_rc = win_rm_tree_non_recursive(deep_test_full);
    printf("  deep_long_path_extract | len~%zu wchar (>320) | status=%s | non_rec_cleanup=%s\n",
           full_wlen, wst_str(l_st), clean_rc == 0 ? "OK" : "FAIL");
    free(deep_test_full);

    /* Section 4: Unprivileged Directory Junction (Reparse Point) Defense */
    printf("\n=== 4. Unprivileged Directory Junction & FILE_FLAG_OPEN_REPARSE_POINT Defense ===\n");
    WCHAR *outside_w = join_long_prefix_w(sbox_long, L"outside_target");
    CreateDirectoryW(outside_w, NULL);
    WCHAR *junc_parent = join_long_prefix_w(sbox_long, L"extract_root");
    CreateDirectoryW(junc_parent, NULL);
    WCHAR *junc_link = join_long_prefix_w(junc_parent, L"sym_dir");
    DWORD jerr = 0;
    const char *jmethod = "";
    int j_created = create_ntfs_junction(junc_link, outside_w, &jerr, &jmethod);
    printf("  junction_create (unprivileged) | rc=%d err=%lu method=%s\n",
           j_created, (unsigned long)jerr, jmethod);

    arcx_win_status_t atk_junc = win_safe_extract_file(junc_parent, "sym_dir/pwned.txt", "evil", 4);
    WCHAR *outside_check = join_long_prefix_w(outside_w, L"pwned.txt");
    int escaped = (GetFileAttributesW(outside_check) != INVALID_FILE_ATTRIBUTES);
    printf("  extract_into_junction          | status=%-20s | outside_file_exists=%d\n",
           wst_str(atk_junc), escaped);
    free(outside_check);
    free(junc_link);
    free(junc_parent);
    free(outside_w);

    /* Section 5: MoveFileExW & File Sharing Lock (ERROR_ACCESS_DENIED / ERROR_SHARING_VIOLATION) */
    printf("\n=== 5. MoveFileExW & File Sharing Lock (ERROR_ACCESS_DENIED / ERROR_SHARING_VIOLATION) ===\n");
    WCHAR *src_w = join_long_prefix_w(sbox_long, L"stage_new.txt");
    WCHAR *dst_ok_w = join_long_prefix_w(sbox_long, L"committed.txt");
    WCHAR *dst_lock_w = join_long_prefix_w(sbox_long, L"locked_dst.txt");

    HANDLE hs = CreateFileW(src_w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hs != INVALID_HANDLE_VALUE) { DWORD w=0; WriteFile(hs, "new", 3, &w, NULL); CloseHandle(hs); }
    BOOL m1 = MoveFileExW(src_w, dst_ok_w, 0);
    DWORD e1 = m1 ? 0 : GetLastError();
    printf("  move_fresh_target              | ok=%d win_err=%lu\n", (int)m1, (unsigned long)e1);

    /* Create locked target & hold open with FILE_SHARE_READ (no DELETE/WRITE sharing!) */
    HANDLE h_init = CreateFileW(dst_lock_w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h_init != INVALID_HANDLE_VALUE) { DWORD w=0; WriteFile(h_init, "orig", 4, &w, NULL); CloseHandle(h_init); }
    HANDLE h_hold = CreateFileW(dst_lock_w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

    HANDLE hs2 = CreateFileW(src_w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hs2 != INVALID_HANDLE_VALUE) { DWORD w=0; WriteFile(hs2, "overwrite", 9, &w, NULL); CloseHandle(hs2); }

    BOOL m2 = MoveFileExW(src_w, dst_lock_w, MOVEFILE_REPLACE_EXISTING);
    DWORD e2 = m2 ? 0 : GetLastError();
    const char *e2_name = (e2 == ERROR_SHARING_VIOLATION) ? "ERROR_SHARING_VIOLATION"
                        : (e2 == ERROR_ACCESS_DENIED)     ? "ERROR_ACCESS_DENIED"
                        :                                   "OTHER";
    printf("  move_locked_replace            | ok=%d win_err=%lu (%s)\n",
           (int)m2, (unsigned long)e2, e2_name);

    /* Conflicting CreateFileW write open while h_hold holds FILE_SHARE_READ -> ERROR_SHARING_VIOLATION (32) */
    HANDLE h_w = CreateFileW(dst_lock_w, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD e3 = (h_w == INVALID_HANDLE_VALUE) ? GetLastError() : 0;
    printf("  open_locked_write              | handle_ok=%d win_err=%lu (%s)\n",
           (h_w != INVALID_HANDLE_VALUE) ? 1 : 0, (unsigned long)e3,
           (e3 == ERROR_SHARING_VIOLATION) ? "ERROR_SHARING_VIOLATION" : "OTHER");
    if (h_w != INVALID_HANDLE_VALUE) CloseHandle(h_w);
    if (h_hold != INVALID_HANDLE_VALUE) CloseHandle(h_hold);
    free(dst_lock_w);
    free(dst_ok_w);
    free(src_w);

    /* Section 6: Real NTFS Volume Semantics (P0-10 Windows Volume Supplement) */
    printf("\n=== 6. Real NTFS Volume Semantics (Case Sensitivity & NFC vs NFD) ===\n");
    WCHAR *f_case1 = join_long_prefix_w(sbox_long, L"Readme.md");
    WCHAR *f_case2 = join_long_prefix_w(sbox_long, L"README.MD");
    HANDLE hc1 = CreateFileW(f_case1, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hc1 != INVALID_HANDLE_VALUE) CloseHandle(hc1);
    HANDLE hc2 = CreateFileW(f_case2, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD ec2 = (hc2 == INVALID_HANDLE_VALUE) ? GetLastError() : 0;
    if (hc2 != INVALID_HANDLE_VALUE) CloseHandle(hc2);
    printf("  ntfs_case_Readme_vs_README     | second_create_new=%s (win_err=%lu)\n",
           (hc2 == INVALID_HANDLE_VALUE) ? "COLLIDED" : "DISTINCT", (unsigned long)ec2);

    /* NFC caf + U+00E9 vs NFD caf + e + U+0301 */
    WCHAR *f_nfc = join_long_prefix_w(sbox_long, L"caf\x00E9_norm.txt");
    WCHAR *f_nfd = join_long_prefix_w(sbox_long, L"cafe\x0301_norm.txt");
    HANDLE hn1 = CreateFileW(f_nfc, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hn1 != INVALID_HANDLE_VALUE) CloseHandle(hn1);
    HANDLE hn2 = CreateFileW(f_nfd, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD en2 = (hn2 == INVALID_HANDLE_VALUE) ? GetLastError() : 0;
    if (hn2 != INVALID_HANDLE_VALUE) CloseHandle(hn2);
    printf("  ntfs_unicode_NFC_vs_NFD        | second_create_new=%s (win_err=%lu)\n",
           (hn2 == INVALID_HANDLE_VALUE) ? "COLLIDED" : "DISTINCT", (unsigned long)en2);
    free(f_nfd);
    free(f_nfc);
    free(f_case2);
    free(f_case1);

    int final_clean = win_rm_tree_non_recursive(sbox_long);
    printf("\nSandbox cleanup rc=%d\n", final_clean);
    free(sbox_long);
    return (l_st == WST_OK && full_wlen > 320u && clean_rc == 0 && j_created == 0 &&
            atk_junc == WST_ERR_REPARSE_POINT && escaped == 0 &&
            m1 && !m2 && (e2 == ERROR_SHARING_VIOLATION || e2 == ERROR_ACCESS_DENIED) &&
            h_w == INVALID_HANDLE_VALUE && e3 == ERROR_SHARING_VIOLATION &&
            final_clean == 0) ? 0 : 1;
}
