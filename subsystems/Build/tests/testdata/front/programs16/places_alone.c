/* switches: /AM /G2s /Ox; /AS /G2s /Oxs; /AL /G3s /Ox; /AM /G0s /Ox */
/* Places, texts and functions whose value nobody wants: what is done to find them is done all the same. */
unsigned results[12];
int numbers[6] = {5, 4, 3, 2, 1, 0}, (*rows)[3] = (int (*)[3])numbers;
volatile int port = 7;
struct both { volatile unsigned low : 3; int rest; } record = {5, 6}, *there = &record;
int calls;
int *next(void) { ++calls; return numbers + calls; }
unsigned walked(char *text) { char *p = text; while (*p) *p++; return (unsigned)(p - text); }
unsigned far_walked(char _far *text) { char _far *p = text; *p++; ++p; p++; *p++; return (unsigned)(p - text); }
unsigned found(int n) { numbers[n++]; there->rest; *next(); next()[n]; *(rows + n++); record.low; return (unsigned)n; }
unsigned counted(int n) { unsigned s = 0; for (n; n--; "step") s += 3; for ("none"; s > 40; numbers) s -= 7; return s; }
unsigned read_only(void) { port; *&port; numbers; found; (void)"text"; "one", port++; return (unsigned)port; }
void _far start(void) {
    char text[9] = "a string";
    results[0] = walked(text);
    results[1] = far_walked(text);
    results[2] = found(1);
    results[3] = (unsigned)calls;
    results[4] = counted(20);
    results[5] = read_only();
    results[6] = calls ? numbers, 3 : 4;
    results[7] = (unsigned)record.low;
    results[8] = (unsigned)text[7];
}
