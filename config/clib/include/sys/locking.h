/* sys/locking.h -- how _locking locks a part of a file. */
#ifndef _INC_LOCKING
#define _INC_LOCKING

#define _LK_UNLCK 0
#define _LK_LOCK 1                      /* tries for ten seconds */
#define _LK_NBLCK 2                     /* tries once */
#define _LK_RLCK 3                      /* as 1 and 2 */
#define _LK_NBRLCK 4

#if !__STDC__                           /* the older names */
#define LK_UNLCK _LK_UNLCK
#define LK_LOCK _LK_LOCK
#define LK_NBLCK _LK_NBLCK
#define LK_RLCK _LK_RLCK
#define LK_NBRLCK _LK_NBRLCK
#endif

#endif
