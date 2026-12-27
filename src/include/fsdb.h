 /*
  * UAE - The Un*x Amiga Emulator
  *
  * Library of functions to make emulated filesystem as independent as
  * possible of the host filesystem's capabilities.
  *
  * Copyright 1999 Bernd Schmidt
  */

#ifndef UAE_FSDB_H
#define UAE_FSDB_H

#include "uae/types.h"
#include <cstddef>		/* size_t (used by my_save_file_atomic) */

#ifndef FSDB_FILE
#define FSDB_FILE _T("_UAEFSDB.___")
#endif

#ifndef FSDB_DIR_SEPARATOR
#define FSDB_DIR_SEPARATOR '/'
#endif

static inline bool nname_is_separator (TCHAR c)
{
	return c == FSDB_DIR_SEPARATOR || c == '/';
}

#define MAX_FILE_NAME_LENGHT 107

/* AmigaOS errors */
#define ERROR_NO_FREE_STORE			103
#define ERROR_BAD_NUMBER			115
#define ERROR_LINE_TOO_LONG			120
#define ERROR_OBJECT_IN_USE			202
#define ERROR_OBJECT_EXISTS			203
#define ERROR_DIR_NOT_FOUND			204
#define ERROR_OBJECT_NOT_AROUND		205
#define ERROR_ACTION_NOT_KNOWN		209
#define ERROR_INVALID_COMPONENT_NAME 210
#define ERROR_INVALID_LOCK			211
#define ERROR_OBJECT_WRONG_TYPE		212
#define ERROR_DISK_WRITE_PROTECTED	214
#define ERROR_DIRECTORY_NOT_EMPTY	216
#define ERROR_DEVICE_NOT_MOUNTED	218
#define ERROR_SEEK_ERROR			219
#define ERROR_COMMENT_TOO_BIG		220
#define ERROR_DISK_IS_FULL			221
#define ERROR_DELETE_PROTECTED		222
#define ERROR_WRITE_PROTECTED		223
#define ERROR_READ_PROTECTED		224
#define ERROR_NOT_A_DOS_DISK		225
#define ERROR_NO_DISK				226
#define ERROR_NO_MORE_ENTRIES		232
#define ERROR_IS_SOFT_LINK			233
#define ERROR_NOT_IMPLEMENTED		236
#define ERROR_RECORD_NOT_LOCKED		240
#define ERROR_LOCK_COLLISION		241
#define ERROR_LOCK_TIMEOUT			242
#define ERROR_UNLOCK_ERROR			243

#define A_FIBF_HIDDEN  (1<<7)
#define A_FIBF_SCRIPT  (1<<6)
#define A_FIBF_PURE    (1<<5)
#define A_FIBF_ARCHIVE (1<<4)
#define A_FIBF_READ    (1<<3)
#define A_FIBF_WRITE   (1<<2)
#define A_FIBF_EXECUTE (1<<1)
#define A_FIBF_DELETE  (1<<0)

struct virtualfilesysobject
{
	int dir;
	TCHAR *comment;
	uae_u32 amigaos_mode;
	uae_u8 *data;
	int size;
};

/* AmigaOS "keys" */
typedef struct a_inode_struct {
#ifdef AINO_DEBUG
    uae_u32 checksum1;
#endif
    /* Circular list of recycleable a_inodes.  */
    struct a_inode_struct *next, *prev;
    /* This a_inode's relatives in the directory structure.  */
    struct a_inode_struct *parent;
    struct a_inode_struct *child, *sibling;
    /* AmigaOS name, and host OS name.  The host OS name is a full path, the
     * AmigaOS name is relative to the parent.  */
    TCHAR *aname;
    TCHAR *nname;
    /* AmigaOS file comment, or NULL if file has none.  */
    TCHAR *comment;
    /* AmigaOS protection bits.  */
    int amigaos_mode;
    /* Unique number for identification.  */
    uae_u32 uniq;
    /* For a directory that is being ExNext()ed, the number of child ainos
       which must be kept locked in core.  */
    unsigned int locked_children;
    /* How many ExNext()s are going on in this directory?  */
    unsigned int exnext_count;
    /* AmigaOS locking bits.  */
    int shlock;
    long db_offset;
    unsigned int dir:1;
    unsigned int softlink:2;
    unsigned int elock:1;
    /* Nonzero if this came from an entry in our database.  */
    unsigned int has_dbentry:1;
    /* Nonzero if this will need an entry in our database.  */
    unsigned int needs_dbentry:1;
    /* This a_inode possibly needs writing back to the database.  */
    unsigned int dirty:1;
    /* If nonzero, this represents a deleted file; the corresponding
     * entry in the database must be cleared.  */
    unsigned int deleted:1;
    /* target volume flag */
    unsigned int volflags;
    /* not equaling unit.mountcount -> not in this volume */
    unsigned int mountcount;
	uae_u64 uniq_external;
	struct virtualfilesysobject *vfso;
#ifdef AINO_DEBUG
    uae_u32 checksum2;
#endif
} a_inode;

typedef struct fsdb_file_info fsdb_file_info;

extern TCHAR *nname_begin (TCHAR *);

extern TCHAR *build_nname (const TCHAR *d, const TCHAR *n);
extern TCHAR *build_aname (const TCHAR *d, const TCHAR *n);
extern char *nname_to_aname (const char *nname, int noconvert);
extern char *aname_to_nname (const char *aname, int ascii);
extern void fsdb_init_file_info (fsdb_file_info *info);
extern int fsdb_read_uaem (const char *nname, fsdb_file_info *info);
extern int fsdb_write_uaem (const char *nname, const fsdb_file_info *info);
extern a_inode *custom_fsdb_lookup_aino_aname (a_inode *base, const TCHAR *aname);
extern a_inode *custom_fsdb_lookup_aino_nname (a_inode *base, const TCHAR *nname);
extern int custom_fsdb_used_as_nname (a_inode *base, const TCHAR *nname);

/* Filesystem-independent functions.  */
extern void fsdb_clean_dir (a_inode *);
extern TCHAR *fsdb_search_dir (const TCHAR *dirname, TCHAR *rel);
extern void fsdb_dir_writeback (a_inode *);
extern int fsdb_used_as_nname (a_inode *base, const TCHAR *);
extern a_inode *fsdb_lookup_aino_aname (a_inode *base, const TCHAR *);
extern a_inode *fsdb_lookup_aino_nname (a_inode *base, const TCHAR *);
extern int fsdb_exists (const TCHAR *nname);
extern int same_aname(const char* an1, const char* an2);

/* Filesystem-dependent functions.  */
extern int fsdb_name_invalid (a_inode *, const TCHAR *n);
extern int fsdb_name_invalid_dir (a_inode *, const TCHAR *n);
extern int fsdb_fill_file_attrs (a_inode *, a_inode *);
extern int fsdb_set_file_attrs (a_inode *);
extern int fsdb_mode_representable_p (const a_inode *, int);
extern int fsdb_mode_supported (const a_inode *);
extern TCHAR *fsdb_create_unique_nname (const a_inode *base, const TCHAR *);

struct my_opendir_s;
struct my_openfile_s;

extern struct my_opendir_s *my_opendir (const TCHAR*, const TCHAR*);
extern struct my_opendir_s *my_opendir (const TCHAR*);
extern void my_closedir (struct my_opendir_s*);
extern int my_readdir (struct my_opendir_s*, TCHAR*);

extern int my_rmdir(const TCHAR* path) noexcept;
extern int my_mkdir (const TCHAR*);
extern int my_unlink(const TCHAR* path) noexcept;
extern int my_rename(const TCHAR* oldname, const TCHAR* newname) noexcept;
/* Atomically replace `filename` with `len` bytes from `data`, preserving the
   previous file's permissions/attributes. On success the data is durable; on
   any failure `filename` is left untouched. Returns true on success. */
[[nodiscard]] extern bool my_save_file_atomic(const TCHAR* filename, const void* data, size_t len) noexcept;
extern int my_setcurrentdir (const TCHAR *curdir, TCHAR *oldcur);
bool my_isfilehidden(const char* path) noexcept;
bool my_setfilehidden(const TCHAR* path, bool hidden) noexcept;

extern struct my_openfile_s *my_open (const TCHAR*, int);
extern void my_close (struct my_openfile_s*);
extern uae_s64 my_lseek(struct my_openfile_s* mos, uae_s64 offset, int whence) noexcept;
extern uae_s64 my_fsize (struct my_openfile_s*);
extern unsigned int my_read (struct my_openfile_s*, void*, unsigned int);
extern unsigned int my_write (struct my_openfile_s*, void*, unsigned int);
extern void my_set_time_explicit(struct my_openfile_s*) noexcept;
extern int my_truncate (const TCHAR *name, uae_u64 len);
extern int dos_errno (void);
extern bool my_existslink(const char* name);
extern bool my_existsfile (const TCHAR *name);
extern bool my_existsfile2(const TCHAR* name);
extern bool my_existsdir (const TCHAR *name);
extern FILE* my_opentext(const TCHAR* name) noexcept;

extern bool my_stat(const TCHAR* name, struct mystat* statbuf) noexcept;
extern bool my_utime (const TCHAR *name, const struct mytimeval *tv);
extern bool my_chmod(const TCHAR* name, uae_u32 mode) noexcept;
extern bool my_resolveshortcut(TCHAR *linkfile, int size);
extern bool my_resolvessymboliclink(TCHAR *linkfile, int size);
extern bool my_resolvesoftlink(TCHAR* linkfile, int size, bool linkonly) noexcept;
extern const TCHAR* my_getfilepart(const TCHAR* filename) noexcept;
extern void my_canonicalize_path(const TCHAR *path, TCHAR *out, int size);
extern int my_issamevolume(const TCHAR *path1, const TCHAR *path2, TCHAR *path);
extern bool my_issamepath(const TCHAR *path1, const TCHAR *path2);
extern bool my_createsoftlink(const TCHAR *path, const TCHAR *target);
extern bool my_createshortcut(const TCHAR *source, const TCHAR *target, const TCHAR *description);
extern bool my_existsfiledir(const TCHAR *name);

#define MYVOLUMEINFO_READONLY 1
#define MYVOLUMEINFO_STREAMS 2
#define MYVOLUMEINFO_ARCHIVE 4
#define MYVOLUMEINFO_REUSABLE 8
#define MYVOLUMEINFO_CDFS 16

extern int my_getvolumeinfo (const TCHAR *root);
extern std::string my_get_sha1_of_file(const char* filepath);

#ifdef AMIBERRY
char* fsdb_native_path(const char* root_dir, const char* amiga_path);
void fsdb_get_file_time(a_inode* node, int* days, int* mins, int* ticks);
int fsdb_set_file_time(a_inode* node, int days, int mins, int ticks);
void fsdb_sync_file_time_from_host(const TCHAR* nname);
int host_errno_to_dos_errno(int err);
bool copyfile(const char* target, const char* source, bool replace);
/* Directory filesystem names (nnames) are a mount root, a host path as given
   in the configuration, followed by ISO-8859-1 Amiga names. Registering the
   root keeps it as it is when nnames are turned into host paths. */
void my_register_mount_root(const TCHAR* root);
#ifdef _WIN32
bool my_nname_backslash_is_separator(const TCHAR* nname, size_t len);
#endif
FILE* my_fopen(const TCHAR* nname, const TCHAR* mode);
int my_remove(const TCHAR* nname);
#endif

#endif /* UAE_FSDB_H */
