/* switches: /AS /G2s /Oxs; /AM /G0s /Ox; /AMw /G3s /Oxs; /AL /G2s /Oxs; /AM /G2s /Od */
/* First values that are far addresses of something in a segment with a name: the linker knows them. */
struct part { char text[6]; int number; };
extern struct part _based(_segname("PARTS")) parts[3];
extern int _based(_segname("COUNTS")) counts[4];
int near_one[3] = {11, 12, 13};
struct both { int first; void _far *place; int _far *number; };
void _far *table[] = {
    (void _far *)((char _far *)&parts + 10),
    (void _far *)parts,
    (void _far *)&parts[2].number,
    (void _far *)((char _far *)&near_one + 2),
    (void _far *)(char _based(_segname("PARTS")) *)&parts[1],
};
struct both both = {5, (void _far *)&counts[1], (int _far *)((char _far *)counts + 4)};
unsigned results[16];
int n;
struct part _based(_segname("PARTS")) parts[3] = {{"ab", 21}, {"cd", 22}, {"ef", 23}};
int _based(_segname("COUNTS")) counts[4] = {31, 32, 33, 34};
void _far start(void)
{
    results[n++] = *((char _far *)table[0] - 2);
    results[n++] = ((struct part _far *)table[1])->number;
    results[n++] = *(int _far *)table[2];
    results[n++] = *(int _far *)table[3];
    results[n++] = ((struct part _far *)table[4])->text[1];
    results[n++] = both.first; results[n++] = *(int _far *)both.place; results[n++] = *both.number;
    *both.number = 7; results[n++] = counts[2];
}
