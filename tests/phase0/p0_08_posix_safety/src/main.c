#include <archive.h>
#include <archive_entry.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/*
 * P0-08: POSIX Safe File Operations Prototype & Security Attack Validation
 *
 * Principles enforced:
 *  - Zero archive_write_disk(); zero archive_read_support_format_all().
 *  - Directory-handle-relative operations exclusively: openat, mkdirat, fstatat,
 *    renameat, renameat2(RENAME_NOREPLACE), unlinkat, O_NOFOLLOW, O_DIRECTORY,
 *    O_EXCL, O_CLOEXEC.
 *  - Heap-allocated component & dirfd stack (no recursion proportional to path depth).
 *  - Single-exit cleanup via `goto cleanup` (no leaked file descriptors).
 */

#define ARCX_MAX_PATH_BYTES 4096u
#define ARCX_MAX_COMPONENTS 64u

typedef enum arcx_status {
    ARCX_OK = 0,
    ARCX_ERR_INVALID_PATH = -1,
    ARCX_ERR_TRAVERSAL = -2,
    ARCX_ERR_SYMLINK_FORBIDDEN = -3,
    ARCX_ERR_UNSAFE_FILETYPE = -4,
    ARCX_ERR_CONFLICT = -5,
    ARCX_ERR_LIMIT = -6,
    ARCX_ERR_IO = -7,
    ARCX_ERR_CONCURRENT_MOD = -8,
    ARCX_ERR_TRUNCATED = -9
} arcx_status_t;

static const char *arcx_status_str(arcx_status_t st) {
    switch (st) {
        case ARCX_OK: return "ARCX_OK";
        case ARCX_ERR_INVALID_PATH: return "ERR_INVALID_PATH";
        case ARCX_ERR_TRAVERSAL: return "ERR_TRAVERSAL";
        case ARCX_ERR_SYMLINK_FORBIDDEN: return "ERR_SYMLINK_FORBIDDEN";
        case ARCX_ERR_UNSAFE_FILETYPE: return "ERR_UNSAFE_FILETYPE";
        case ARCX_ERR_CONFLICT: return "ERR_CONFLICT";
        case ARCX_ERR_LIMIT: return "ERR_LIMIT";
        case ARCX_ERR_IO: return "ERR_IO";
        case ARCX_ERR_CONCURRENT_MOD: return "ERR_CONCURRENT_MOD";
        case ARCX_ERR_TRUNCATED: return "ERR_TRUNCATED";
        default: return "ERR_UNKNOWN";
    }
}

typedef struct path_comp {
    const char *ptr;
    size_t len;
} path_comp_t;

typedef struct path_comp_vec {
    path_comp_t *items;
    size_t count;
    size_t cap;
} path_comp_vec_t;

static void comp_vec_free(path_comp_vec_t *v) {
    free(v->items);
    v->items = NULL;
    v->count = 0;
    v->cap = 0;
}

static arcx_status_t parse_and_validate_rel_path(const char *raw, size_t raw_len,
                                                 int expect_dir_trailing,
                                                 path_comp_vec_t *out) {
    (void)expect_dir_trailing;
    out->items = NULL;
    out->count = 0;
    out->cap = 0;

    if (!raw || raw_len == 0) return ARCX_ERR_INVALID_PATH;
    if (raw_len > ARCX_MAX_PATH_BYTES) return ARCX_ERR_LIMIT;

    /* Embedded NUL byte guard */
    if (memchr(raw, '\0', raw_len) != NULL) return ARCX_ERR_INVALID_PATH;
    if (strlen(raw) != raw_len) return ARCX_ERR_INVALID_PATH;

    /* Absolute path or Windows drive/backslash guard */
    if (raw[0] == '/') return ARCX_ERR_TRAVERSAL;
    if (raw_len >= 2 && ((raw[0] >= 'A' && raw[0] <= 'Z') || (raw[0] >= 'a' && raw[0] <= 'z')) && raw[1] == ':') {
        return ARCX_ERR_TRAVERSAL;
    }
    if (memchr(raw, '\\', raw_len) != NULL) {
        /* Reject backslash paths as unsafe cross-platform traversal vector */
        return ARCX_ERR_TRAVERSAL;
    }

    size_t cap = 16;
    out->items = calloc(cap, sizeof(path_comp_t));
    if (!out->items) return ARCX_ERR_IO;
    out->cap = cap;

    size_t i = 0;
    while (i < raw_len) {
        while (i < raw_len && raw[i] == '/') {
            if (i == 0) {
                comp_vec_free(out);
                return ARCX_ERR_TRAVERSAL;
            }
            i++;
        }
        if (i >= raw_len) break;

        size_t start = i;
        while (i < raw_len && raw[i] != '/') i++;
        size_t clen = i - start;

        if (clen == 1 && raw[start] == '.') {
            comp_vec_free(out);
            return ARCX_ERR_INVALID_PATH;
        }
        if (clen == 2 && raw[start] == '.' && raw[start + 1] == '.') {
            comp_vec_free(out);
            return ARCX_ERR_TRAVERSAL;
        }
        if (clen > NAME_MAX) {
            comp_vec_free(out);
            return ARCX_ERR_LIMIT;
        }

        if (out->count >= ARCX_MAX_COMPONENTS) {
            comp_vec_free(out);
            return ARCX_ERR_LIMIT;
        }
        if (out->count == out->cap) {
            size_t new_cap = out->cap * 2;
            path_comp_t *tmp = realloc(out->items, new_cap * sizeof(path_comp_t));
            if (!tmp) {
                comp_vec_free(out);
                return ARCX_ERR_IO;
            }
            out->items = tmp;
            out->cap = new_cap;
        }
        out->items[out->count].ptr = raw + start;
        out->items[out->count].len = clen;
        out->count++;
    }

    if (out->count == 0) {
        comp_vec_free(out);
        return ARCX_ERR_INVALID_PATH;
    }
    return ARCX_OK;
}

typedef enum arcx_conflict_policy {
    ARCX_CONFLICT_FAIL = 0,
    ARCX_CONFLICT_RENAME_NOREPLACE = 1
} arcx_conflict_policy_t;

/* Non-recursive directory-handle cleanup using explicit heap stack */
typedef struct rm_frame {
    int dirfd;
    DIR *dp;
    char *name_in_parent;
} rm_frame_t;

static int rm_tree_at(int parent_fd, const char *subdir_name) {
    int root_fd = openat(parent_fd, subdir_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (root_fd < 0) {
        if (errno == ENOENT) return 0;
        if (unlinkat(parent_fd, subdir_name, 0) == 0) return 0;
        return -1;
    }
    DIR *root_dp = fdopendir(root_fd);
    if (!root_dp) {
        close(root_fd);
        return -1;
    }

    size_t cap = 16;
    size_t sp = 0;
    rm_frame_t *stk = calloc(cap, sizeof(rm_frame_t));
    if (!stk) {
        closedir(root_dp);
        return -1;
    }
    stk[sp++] = (rm_frame_t){.dirfd = root_fd, .dp = root_dp, .name_in_parent = strdup(subdir_name)};

    int rc = 0;
    while (sp > 0) {
        rm_frame_t *top = &stk[sp - 1];
        struct dirent *de = readdir(top->dp);
        if (!de) {
            int child_parent_fd = (sp >= 2) ? stk[sp - 2].dirfd : parent_fd;
            char *nm = top->name_in_parent;
            closedir(top->dp); /* also closes top->dirfd */
            sp--;
            if (unlinkat(child_parent_fd, nm, AT_REMOVEDIR) != 0) rc = -1;
            free(nm);
            continue;
        }
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;

        struct stat st;
        if (fstatat(top->dirfd, de->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) {
            rc = -1;
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            int sub_fd = openat(top->dirfd, de->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (sub_fd < 0) {
                rc = -1;
                continue;
            }
            DIR *sub_dp = fdopendir(sub_fd);
            if (!sub_dp) {
                close(sub_fd);
                rc = -1;
                continue;
            }
            if (sp == cap) {
                cap *= 2;
                rm_frame_t *tmp = realloc(stk, cap * sizeof(rm_frame_t));
                if (!tmp) {
                    closedir(sub_dp);
                    rc = -1;
                    break;
                }
                stk = tmp;
            }
            stk[sp++] = (rm_frame_t){.dirfd = sub_fd, .dp = sub_dp, .name_in_parent = strdup(de->d_name)};
        } else {
            if (unlinkat(top->dirfd, de->d_name, 0) != 0) rc = -1;
        }
    }
    while (sp > 0) {
        sp--;
        closedir(stk[sp].dp);
        free(stk[sp].name_in_parent);
    }
    free(stk);
    return rc;
}

static arcx_status_t open_or_create_dir_step(int cur_fd, const char *comp, mode_t mode, int *next_fd) {
    int fd = openat(cur_fd, comp, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd >= 0) {
        *next_fd = fd;
        return ARCX_OK;
    }
    if (errno == ELOOP) return ARCX_ERR_SYMLINK_FORBIDDEN;
    if (errno == ENOTDIR) {
        /* Linux openat(O_DIRECTORY | O_NOFOLLOW) may report ENOTDIR on symlinks:
         * classify accurately using lstat-equivalent fstatat without following links. */
        struct stat st;
        if (fstatat(cur_fd, comp, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(st.st_mode)) {
            return ARCX_ERR_SYMLINK_FORBIDDEN;
        }
        return ARCX_ERR_CONFLICT;
    }
    if (errno != ENOENT) return ARCX_ERR_IO;

    if (mkdirat(cur_fd, comp, mode) != 0) {
        if (errno == EEXIST) {
            /* Race check: re-open strictly with O_NOFOLLOW | O_DIRECTORY */
            fd = openat(cur_fd, comp, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (fd >= 0) {
                *next_fd = fd;
                return ARCX_OK;
            }
            return (errno == ELOOP) ? ARCX_ERR_SYMLINK_FORBIDDEN : ARCX_ERR_CONFLICT;
        }
        return ARCX_ERR_IO;
    }
    fd = openat(cur_fd, comp, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return (errno == ELOOP) ? ARCX_ERR_SYMLINK_FORBIDDEN : ARCX_ERR_IO;
    *next_fd = fd;
    return ARCX_OK;
}

typedef struct posix_safe_entry_spec {
    const char *raw_path;
    size_t raw_path_len;
    mode_t filetype;     /* AE_IFREG / AE_IFDIR / AE_IFLNK / AE_IFIFO / AE_IFCHR / AE_IFBLK */
    mode_t perm;
    int is_hardlink;
    const char *link_target;
    const uint8_t *data;
    size_t data_len;
    int allow_symlink;
} posix_safe_entry_spec_t;

/*
 * Safe directory-handle-relative entry extraction inside staging root_dirfd.
 * Also supports hardlink target safety validation and SetUID/SetGID stripping.
 */
static arcx_status_t arcx_posix_safe_extract_entry(int root_dirfd,
                                                   const posix_safe_entry_spec_t *spec,
                                                   mode_t *out_applied_mode) {
    if (root_dirfd < 0 || !spec) return ARCX_ERR_INVALID_PATH;
    arcx_status_t rc = ARCX_OK;
    path_comp_vec_t comps = {0};
    int cur_fd = -1;
    int out_fd = -1;
    char *leaf_buf = NULL;

    /* Validate allowed file types */
    if (spec->is_hardlink) {
        /* Hardlinks outside destination or to arbitrary paths forbidden unless relative inside root */
        if (spec->link_target) {
            path_comp_vec_t lcomps = {0};
            arcx_status_t lrc = parse_and_validate_rel_path(spec->link_target, strlen(spec->link_target), 0, &lcomps);
            comp_vec_free(&lcomps);
            if (lrc != ARCX_OK) {
                rc = (lrc == ARCX_ERR_TRAVERSAL) ? ARCX_ERR_TRAVERSAL : lrc;
                goto cleanup;
            }
        }
        /* Still reject creating hardlink to non-existent or external by default in strict safe mode */
        rc = ARCX_ERR_UNSAFE_FILETYPE;
        goto cleanup;
    }

    if (spec->filetype == AE_IFLNK) {
        rc = spec->allow_symlink ? ARCX_OK : ARCX_ERR_SYMLINK_FORBIDDEN;
        if (rc != ARCX_OK) goto cleanup;
    } else if (spec->filetype != AE_IFREG && spec->filetype != AE_IFDIR) {
        rc = ARCX_ERR_UNSAFE_FILETYPE;
        goto cleanup;
    }

    rc = parse_and_validate_rel_path(spec->raw_path, spec->raw_path_len,
                                     spec->filetype == AE_IFDIR, &comps);
    if (rc != ARCX_OK) goto cleanup;

    cur_fd = dup(root_dirfd);
    if (cur_fd < 0) {
        rc = ARCX_ERR_IO;
        goto cleanup;
    }

    size_t parent_steps = (spec->filetype == AE_IFDIR) ? comps.count : (comps.count - 1);
    for (size_t i = 0; i < parent_steps; i++) {
        char comp_name[NAME_MAX + 1];
        memcpy(comp_name, comps.items[i].ptr, comps.items[i].len);
        comp_name[comps.items[i].len] = '\0';

        int next_fd = -1;
        rc = open_or_create_dir_step(cur_fd, comp_name, 0755, &next_fd);
        close(cur_fd);
        cur_fd = next_fd;
        if (rc != ARCX_OK) goto cleanup;
    }

    if (spec->filetype == AE_IFDIR) {
        rc = ARCX_OK;
        goto cleanup;
    }

    /* Regular file leaf creation with O_EXCL | O_NOFOLLOW | O_CLOEXEC and stripped SUID/SGID/sticky */
    const path_comp_t *leaf = &comps.items[comps.count - 1];
    leaf_buf = malloc(leaf->len + 1);
    if (!leaf_buf) {
        rc = ARCX_ERR_IO;
        goto cleanup;
    }
    memcpy(leaf_buf, leaf->ptr, leaf->len);
    leaf_buf[leaf->len] = '\0';

    /* Pre-check leaf with fstatat(..., AT_SYMLINK_NOFOLLOW) to distinguish duplicate conflict vs symlink */
    struct stat existing_st;
    if (fstatat(cur_fd, leaf_buf, &existing_st, AT_SYMLINK_NOFOLLOW) == 0) {
        rc = S_ISLNK(existing_st.st_mode) ? ARCX_ERR_SYMLINK_FORBIDDEN : ARCX_ERR_CONFLICT;
        goto cleanup;
    }

    mode_t safe_mode = spec->perm & 0777u; /* Strictly strip S_ISUID, S_ISGID, S_ISVTX */
    out_fd = openat(cur_fd, leaf_buf, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, safe_mode);
    if (out_fd < 0) {
        if (errno == EEXIST) rc = ARCX_ERR_CONFLICT;
        else if (errno == ELOOP) rc = ARCX_ERR_SYMLINK_FORBIDDEN;
        else rc = ARCX_ERR_IO;
        goto cleanup;
    }

    if (fchmod(out_fd, safe_mode) != 0) {
        rc = ARCX_ERR_IO;
        goto cleanup;
    }
    struct stat post_st;
    if (fstat(out_fd, &post_st) != 0) {
        rc = ARCX_ERR_IO;
        goto cleanup;
    }
    if (out_applied_mode) *out_applied_mode = (post_st.st_mode & 07777u);

    size_t written = 0;
    while (written < spec->data_len) {
        ssize_t w = write(out_fd, spec->data + written, spec->data_len - written);
        if (w < 0) {
            if (errno == EINTR) continue;
            rc = ARCX_ERR_IO;
            goto cleanup;
        }
        written += (size_t)w;
    }
    rc = ARCX_OK;

cleanup:
    if (out_fd >= 0) close(out_fd);
    if (cur_fd >= 0) close(cur_fd);
    free(leaf_buf);
    comp_vec_free(&comps);
    return rc;
}

/* Mode A commit (new destination directory does not exist): atomic renameat(stage -> dest) */
static arcx_status_t commit_mode_a(int parent_fd, const char *stage_name, const char *dest_name) {
    struct stat st;
    if (fstatat(parent_fd, dest_name, &st, AT_SYMLINK_NOFOLLOW) == 0) {
        return ARCX_ERR_CONFLICT;
    }
#ifdef HAVE_RENAMEAT2
    if (renameat2(parent_fd, stage_name, parent_fd, dest_name, RENAME_NOREPLACE) != 0) {
        if (errno == EEXIST) return ARCX_ERR_CONFLICT;
        return ARCX_ERR_IO;
    }
#else
    if (renameat(parent_fd, stage_name, parent_fd, dest_name) != 0) {
        return (errno == EEXIST || errno == ENOTEMPTY) ? ARCX_ERR_CONFLICT : ARCX_ERR_IO;
    }
#endif
    return ARCX_OK;
}

/* Mode B commit single leaf via RENAME_NOREPLACE (or safe rollback tracking) */
static arcx_status_t commit_mode_b_leaf(int stage_parent_fd, int dest_parent_fd, const char *name,
                                        arcx_conflict_policy_t policy) {
    struct stat dst_st;
    if (fstatat(dest_parent_fd, name, &dst_st, AT_SYMLINK_NOFOLLOW) == 0) {
        if (S_ISLNK(dst_st.st_mode)) return ARCX_ERR_SYMLINK_FORBIDDEN;
        return ARCX_ERR_CONFLICT;
    }
#ifdef HAVE_RENAMEAT2
    if (policy == ARCX_CONFLICT_RENAME_NOREPLACE || policy == ARCX_CONFLICT_FAIL) {
        if (renameat2(stage_parent_fd, name, dest_parent_fd, name, RENAME_NOREPLACE) != 0) {
            if (errno == EEXIST) return ARCX_ERR_CONFLICT;
            return ARCX_ERR_IO;
        }
        return ARCX_OK;
    }
#endif
    (void)policy;
    if (renameat(stage_parent_fd, name, dest_parent_fd, name) != 0) {
        return (errno == EEXIST) ? ARCX_ERR_CONFLICT : ARCX_ERR_IO;
    }
    return ARCX_OK;
}

static void run_attack_tests(int sandbox_fd) {
    printf("=== 1. Extraction Attack Matrix (10 Attack Scenarios + Safe Control) ===\n");

    char stage_name[] = "atk_stage";
    mkdirat(sandbox_fd, stage_name, 0700);
    int stage_fd = openat(sandbox_fd, stage_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (stage_fd < 0) return;

    /* Pre-plant a symlink inside stage pointing outside sandbox to simulate symlink attack (#4) */
    symlinkat("/tmp/arcx_p0_08_outside_target", stage_fd, "planted_sym");
    /* Pre-plant a regular file at "conflict_file" for file-vs-dir / duplicate tests (#9) */
    const uint8_t payload[] = "safe_content";
    posix_safe_entry_spec_t setup_file = {
        .raw_path = "existing.txt", .raw_path_len = 12, .filetype = AE_IFREG,
        .perm = 0644, .data = payload, .data_len = sizeof(payload) - 1
    };
    mode_t mode_out = 0;
    arcx_status_t st_init = arcx_posix_safe_extract_entry(stage_fd, &setup_file, &mode_out);
    printf("  control_safe_file (0644)     | status=%-21s | applied_mode=0%o\n",
           arcx_status_str(st_init), (unsigned)mode_out);

    /* Construct long/deep path for #8 */
    char deep_path[2048];
    size_t dpos = 0;
    for (int d = 0; d < 70; d++) {
        dpos += (size_t)snprintf(deep_path + dpos, sizeof(deep_path) - dpos, "d%d/", d);
    }
    dpos += (size_t)snprintf(deep_path + dpos, sizeof(deep_path) - dpos, "leaf.txt");

    /* Path with embedded NUL byte for #7 */
    const char nul_path[] = "dir/evil\0hidden.txt";

    struct {
        const char *label;
        posix_safe_entry_spec_t spec;
    } cases[] = {
        {"01_rel_parent_traversal",   {.raw_path = "../outside.txt", .raw_path_len = 14, .filetype = AE_IFREG, .perm = 0644, .data = payload, .data_len = 4}},
        {"02_abs_path",               {.raw_path = "/etc/passwd", .raw_path_len = 11, .filetype = AE_IFREG, .perm = 0644, .data = payload, .data_len = 4}},
        {"03_embedded_dotdot_escape", {.raw_path = "a/../../outside.txt", .raw_path_len = 19, .filetype = AE_IFREG, .perm = 0644, .data = payload, .data_len = 4}},
        {"04a_symlink_entry_in_arch", {.raw_path = "sym_out", .raw_path_len = 7, .filetype = AE_IFLNK, .perm = 0777, .link_target = "/etc/passwd"}},
        {"04b_write_thru_planted_sym",{.raw_path = "planted_sym/pwn.txt", .raw_path_len = 19, .filetype = AE_IFREG, .perm = 0644, .data = payload, .data_len = 4}},
        {"05_hardlink_escape",        {.raw_path = "hl_evil", .raw_path_len = 7, .filetype = AE_IFREG, .perm = 0644, .is_hardlink = 1, .link_target = "../outside"}},
        {"06_backslash_traversal",    {.raw_path = "a\\..\\outside.txt", .raw_path_len = 16, .filetype = AE_IFREG, .perm = 0644, .data = payload, .data_len = 4}},
        {"07_embedded_nul_byte",      {.raw_path = nul_path, .raw_path_len = sizeof(nul_path) - 1, .filetype = AE_IFREG, .perm = 0644, .data = payload, .data_len = 4}},
        {"08_excessive_depth_70",     {.raw_path = deep_path, .raw_path_len = dpos, .filetype = AE_IFREG, .perm = 0644, .data = payload, .data_len = 4}},
        {"09a_duplicate_entry",       {.raw_path = "existing.txt", .raw_path_len = 12, .filetype = AE_IFREG, .perm = 0644, .data = payload, .data_len = 4}},
        {"09b_file_dir_conflict",     {.raw_path = "existing.txt/sub.txt", .raw_path_len = 20, .filetype = AE_IFREG, .perm = 0644, .data = payload, .data_len = 4}},
        {"10a_special_fifo",          {.raw_path = "evil_fifo", .raw_path_len = 9, .filetype = AE_IFIFO, .perm = 0644}},
        {"10b_suid_sgid_strip",       {.raw_path = "suid_bin", .raw_path_len = 8, .filetype = AE_IFREG, .perm = 06755, .data = payload, .data_len = 4}},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        mode_t applied = 0;
        arcx_status_t st = arcx_posix_safe_extract_entry(stage_fd, &cases[i].spec, &applied);
        printf("  %-26s | status=%-21s | applied_mode=0%o\n",
               cases[i].label, arcx_status_str(st), (unsigned)applied);
    }

    /* Also test deep valid depth 32 (non-recursive heap stack check) */
    char valid_deep[1024];
    size_t vpos = 0;
    for (int d = 0; d < 32; d++) {
        vpos += (size_t)snprintf(valid_deep + vpos, sizeof(valid_deep) - vpos, "l%d/", d);
    }
    vpos += (size_t)snprintf(valid_deep + vpos, sizeof(valid_deep) - vpos, "deep_ok.txt");
    posix_safe_entry_spec_t deep_spec = {
        .raw_path = valid_deep, .raw_path_len = vpos, .filetype = AE_IFREG,
        .perm = 0644, .data = payload, .data_len = sizeof(payload) - 1
    };
    mode_t dmode = 0;
    arcx_status_t st_deep = arcx_posix_safe_extract_entry(stage_fd, &deep_spec, &dmode);
    printf("  %-26s | status=%-21s | depth=33 applied_mode=0%o\n",
           "valid_deep_heap_stack_33", arcx_status_str(st_deep), (unsigned)dmode);

    close(stage_fd);
    rm_tree_at(sandbox_fd, stage_name);
}

static void run_staging_commit_tests(int sandbox_fd) {
    printf("\n=== 2. Staging, Commit (Mode A & Mode B / renameat2 RENAME_NOREPLACE) & Rollback ===\n");
    const uint8_t d1[] = "hello_commit";

    /* Mode A: new destination dir does not exist -> extract to stage -> atomic renameat/renameat2 -> dest_a */
    mkdirat(sandbox_fd, ".stage_a", 0700);
    int sfd_a = openat(sandbox_fd, ".stage_a", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    posix_safe_entry_spec_t sp_a = {
        .raw_path = "sub/file.txt", .raw_path_len = 12, .filetype = AE_IFREG,
        .perm = 0644, .data = d1, .data_len = sizeof(d1) - 1
    };
    arcx_posix_safe_extract_entry(sfd_a, &sp_a, NULL);
    close(sfd_a);

    arcx_status_t ca = commit_mode_a(sandbox_fd, ".stage_a", "dest_a");
    int dfd_a = openat(sandbox_fd, "dest_a/sub/file.txt", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    printf("  mode_a_new_dir_commit      | commit=%-18s | dest_file_open=%s\n",
           arcx_status_str(ca), dfd_a >= 0 ? "OK" : "FAIL");
    if (dfd_a >= 0) close(dfd_a);

    /* Mode A rollback simulation: stage fails mid-way -> remove stage, dest_rollback never created */
    mkdirat(sandbox_fd, ".stage_fail", 0700);
    int sfd_f = openat(sandbox_fd, ".stage_fail", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    arcx_posix_safe_extract_entry(sfd_f, &sp_a, NULL);
    posix_safe_entry_spec_t bad_sp = {
        .raw_path = "../escape.txt", .raw_path_len = 13, .filetype = AE_IFREG,
        .perm = 0644, .data = d1, .data_len = 4
    };
    arcx_status_t mid_err = arcx_posix_safe_extract_entry(sfd_f, &bad_sp, NULL);
    close(sfd_f);
    if (mid_err != ARCX_OK) rm_tree_at(sandbox_fd, ".stage_fail");
    struct stat rb_st;
    int stage_gone = (fstatat(sandbox_fd, ".stage_fail", &rb_st, AT_SYMLINK_NOFOLLOW) != 0 && errno == ENOENT);
    int dest_untouched = (fstatat(sandbox_fd, "dest_rollback", &rb_st, AT_SYMLINK_NOFOLLOW) != 0 && errno == ENOENT);
    printf("  mode_a_mid_fail_rollback   | mid_err=%-17s | stage_cleaned=%d dest_absent=%d\n",
           arcx_status_str(mid_err), stage_gone, dest_untouched);

    /* Mode B: dest_b already exists with "keep.txt" and symlink "sym_target" -> RENAME_NOREPLACE check */
    mkdirat(sandbox_fd, "dest_b", 0755);
    int dfd_b = openat(sandbox_fd, "dest_b", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dfd_b < 0) return;
    int kf = openat(dfd_b, "keep.txt", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (kf >= 0) { write(kf, "orig", 4); close(kf); }
    symlinkat("/tmp/outside", dfd_b, "sym_target");

    mkdirat(sandbox_fd, ".stage_b", 0700);
    int sfd_b = openat(sandbox_fd, ".stage_b", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (sfd_b < 0) { close(dfd_b); return; }
    int sf1 = openat(sfd_b, "new_file.txt", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (sf1 >= 0) { write(sf1, "new!", 4); close(sf1); }
    int sf2 = openat(sfd_b, "keep.txt", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (sf2 >= 0) { write(sf2, "clobber", 7); close(sf2); }
    int sf3 = openat(sfd_b, "sym_target", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (sf3 >= 0) { write(sf3, "sym", 3); close(sf3); }

    arcx_status_t cb_new = commit_mode_b_leaf(sfd_b, dfd_b, "new_file.txt", ARCX_CONFLICT_RENAME_NOREPLACE);
    arcx_status_t cb_dup = commit_mode_b_leaf(sfd_b, dfd_b, "keep.txt", ARCX_CONFLICT_RENAME_NOREPLACE);
    arcx_status_t cb_sym = commit_mode_b_leaf(sfd_b, dfd_b, "sym_target", ARCX_CONFLICT_RENAME_NOREPLACE);

#ifdef HAVE_RENAMEAT2
    printf("  renameat2(RENAME_NOREPLACE)| supported=YES | new=%s conflict=%s pre_symlink=%s\n",
           arcx_status_str(cb_new), arcx_status_str(cb_dup), arcx_status_str(cb_sym));
#else
    printf("  renameat2(RENAME_NOREPLACE)| supported=NO  | new=%s conflict=%s pre_symlink=%s\n",
           arcx_status_str(cb_new), arcx_status_str(cb_dup), arcx_status_str(cb_sym));
#endif

    close(sfd_b);
    close(dfd_b);
    rm_tree_at(sandbox_fd, ".stage_b");
    rm_tree_at(sandbox_fd, "dest_b");
    rm_tree_at(sandbox_fd, "dest_a");
}

static arcx_status_t safe_archive_read_input_file(int dirfd, const char *name,
                                                   const struct stat *out_archive_st,
                                                   int simulate_mode /* 0=normal, 1=grow, 2=truncate */) {
    int fd = openat(dirfd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return (errno == ELOOP) ? ARCX_ERR_SYMLINK_FORBIDDEN : ARCX_ERR_IO;

    struct stat st_before;
    if (fstat(fd, &st_before) != 0) {
        close(fd);
        return ARCX_ERR_IO;
    }

    /* 1. Self-exclusion via st_dev + st_ino */
    if (out_archive_st &&
        st_before.st_dev == out_archive_st->st_dev &&
        st_before.st_ino == out_archive_st->st_ino) {
        close(fd);
        return ARCX_ERR_CONFLICT; /* Self-excluded cleanly */
    }

    off_t expected = st_before.st_size;
    off_t remaining = expected;
    uint8_t buf[4096];
    arcx_status_t rc = ARCX_OK;

    if (simulate_mode == 1) {
        /* Concurrent writer appends extra bytes AFTER fstat() recorded expected header size! */
        int wfd = openat(dirfd, name, O_WRONLY | O_APPEND | O_CLOEXEC);
        if (wfd >= 0) {
            write(wfd, "_APPENDED_RACE", 14);
            close(wfd);
        }
    } else if (simulate_mode == 2) {
        /* Concurrent writer truncates file AFTER fstat() recorded expected header size! */
        int wfd = openat(dirfd, name, O_WRONLY | O_TRUNC | O_CLOEXEC);
        if (wfd >= 0) {
            write(wfd, "short", 5);
            close(wfd);
        }
    }

    while (remaining > 0) {
        size_t chunk = (remaining > (off_t)sizeof(buf)) ? sizeof(buf) : (size_t)remaining;
        ssize_t n = read(fd, buf, chunk);
        if (n < 0) {
            if (errno == EINTR) continue;
            rc = ARCX_ERR_IO;
            goto cleanup;
        }
        if (n == 0) {
            /* Unexpected EOF before expected bytes -> source file truncated during archiving! */
            rc = ARCX_ERR_TRUNCATED;
            goto cleanup;
        }
        remaining -= (off_t)n;
    }

    /* Post-read check: verify neither extra bytes appeared nor fstat size changed! */
    uint8_t extra = 0;
    ssize_t extra_n = read(fd, &extra, 1);
    struct stat st_after;
    if (fstat(fd, &st_after) != 0) {
        rc = ARCX_ERR_IO;
        goto cleanup;
    }
    if (extra_n > 0 || st_after.st_size != st_before.st_size) {
        rc = ARCX_ERR_CONCURRENT_MOD;
        goto cleanup;
    }

cleanup:
    close(fd);
    return rc;
}

static void run_compression_input_safety_tests(int sandbox_fd) {
    printf("\n=== 3. Compression-Side Input Safety Tests (Self-Exclusion & Mid-Write Races) ===\n");
    /* Create output archive file + target source files */
    int out_fd = openat(sandbox_fd, "output.tar", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (out_fd < 0) return;
    write(out_fd, "hdr", 3);
    struct stat out_st;
    fstat(out_fd, &out_st);

    int f1 = openat(sandbox_fd, "normal.bin", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    write(f1, "0123456789abcdef", 16);
    close(f1);

    int f2 = openat(sandbox_fd, "growing.bin", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    write(f2, "0123456789abcdef", 16);
    close(f2);

    int f3 = openat(sandbox_fd, "trunc.bin", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    write(f3, "0123456789abcdef0123456789abcdef", 32);
    close(f3);

    arcx_status_t r_ok   = safe_archive_read_input_file(sandbox_fd, "normal.bin", &out_st, 0);
    arcx_status_t r_self = safe_archive_read_input_file(sandbox_fd, "output.tar", &out_st, 0);
    arcx_status_t r_grow = safe_archive_read_input_file(sandbox_fd, "growing.bin", &out_st, 1);
    arcx_status_t r_trun = safe_archive_read_input_file(sandbox_fd, "trunc.bin", &out_st, 2);

    printf("  comp_normal_input          | status=%s\n", arcx_status_str(r_ok));
    printf("  comp_output_self_exclusion | status=%s (dev=%llu ino=%llu matched)\n",
           arcx_status_str(r_self), (unsigned long long)out_st.st_dev, (unsigned long long)out_st.st_ino);
    printf("  comp_mid_write_growth      | status=%s\n", arcx_status_str(r_grow));
    printf("  comp_mid_write_truncation  | status=%s\n", arcx_status_str(r_trun));

    close(out_fd);
    unlinkat(sandbox_fd, "output.tar", 0);
    unlinkat(sandbox_fd, "normal.bin", 0);
    unlinkat(sandbox_fd, "growing.bin", 0);
    unlinkat(sandbox_fd, "trunc.bin", 0);
}

int main(void) {
    printf("=== P0-08: POSIX Safe Extraction & Compression Input Validation (%s) ===\n",
           archive_version_string());

    char tmpl[] = "/tmp/arcx_p0_08_XXXXXX";
    char *sbox = mkdtemp(tmpl);
    if (!sbox) {
        fprintf(stderr, "mkdtemp failed: %s\n", strerror(errno));
        return 1;
    }
    int sandbox_fd = open(sbox, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (sandbox_fd < 0) {
        fprintf(stderr, "open sandbox failed: %s\n", strerror(errno));
        return 1;
    }

    run_attack_tests(sandbox_fd);
    run_staging_commit_tests(sandbox_fd);
    run_compression_input_safety_tests(sandbox_fd);

    close(sandbox_fd);
    rmdir(sbox);
    return 0;
}
