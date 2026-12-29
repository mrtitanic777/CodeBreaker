/* switches: /AM /G2s /Oxs; /AL /G2s /Ox; /AS /G0s /Oxs; /AMw /G3s /Oxs */
/* Offsets from what a pointer holds. */
unsigned results[8];
char *start_of;
char text[] = "0123456789";
char by_pointer(char _based(start_of) *p) { return p[2]; }
char _based(start_of) *kept;
void _far start(void)
{
    start_of = text;
    results[0] = by_pointer((char _based(start_of) *)3);
    kept = (char _based(start_of) *)1; results[1] = *kept++; results[2] = *++kept; *kept = 65; results[3] = text[3];
    start_of += 2; results[4] = *kept; results[5] = kept[1] = 9; results[6] = text[6];
}
