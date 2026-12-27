/* The builder as a command, for other systems and for tests */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"

static void show(void *ctx, int percent, const char *what) { (void)ctx; fprintf(stderr, "\r%3d%% %-50s", percent, what); if (percent == 100) fprintf(stderr, "\n"); }

int main(int argc, char **argv)
{
	static const char *const option[NEXTRA] = {"--title-music", "--menu-music", "--start-sound", "--logo", "--team", "--controller"};
	static struct rom rom[4];
	int roms = 0;
	static struct media media[NEXTRA];
	struct job j = {.progress = show};
	const char *out = "SonicCompilationN64.z64", *why;
	double loop[2][2] = {{-1, 0}, {-1, 0}};         /* seconds; from < 0: not given */
	for (int i = 1; i < argc; i++) {
		int x = 0;
		while (x < NEXTRA && strcmp(argv[i], option[x])) x++;
		if (!strcmp(argv[i], "--no-team")) { j.no_team = 1; continue; }
		if (!strcmp(argv[i], "-o") && i + 1 < argc) { out = argv[++i]; continue; }
		if (!strcmp(argv[i], "--quiet")) { j.progress = 0; continue; }
		if (!strcmp(argv[i], "--add") && i + 1 < argc) { j.add = argv[++i]; continue; }
		if ((!strcmp(argv[i], "--title-loop") || !strcmp(argv[i], "--menu-loop")) && i + 1 < argc) {
			double *l = loop[argv[i][2] == 'm'];
			if (sscanf(argv[++i], "%lf%*[ -]%lf", &l[0], &l[1]) < 1) { fprintf(stderr, "%s: not a pair of numbers\n", argv[i]); return 2; }
			continue;
		}
		if (argv[i][0] == '-' && (x == NEXTRA || i + 1 >= argc)) {
			fprintf(stderr, "use: %s ROM [ROM ROM] [-o OUT.z64]", argv[0]);
			for (x = 0; x < NEXTRA; x++) fprintf(stderr, " [%s FILE]", option[x]);
			fprintf(stderr, " [--title-loop \"FROM TO\"] [--menu-loop \"FROM TO\"] [--no-team] [--quiet]\n");
			return 2;
		}
		const char *name = x < NEXTRA ? argv[++i] : argv[i];
		blob b = file_read(name);
		if (!b.p) { fprintf(stderr, "%s: cannot be read\n", name); return 1; }
		if (x < NEXTRA) {
			if ((why = media_read(&media[x], b, X_IS_SOUND(x)))) { fprintf(stderr, "%s: %s\n", name, why); return 1; }
			j.extra[x] = &media[x];
			if (x <= X_MENU && media[x].loop0 >= 0) { j.loop[x][0] = media[x].loop0; j.loop[x][1] = media[x].loop1; }
		} else {
			if (roms == 4) { fprintf(stderr, "too many ROMs\n"); return 2; }
			struct rom *r = &rom[roms++];
			rom_identify(r, b);
			if (!r->usable) { fprintf(stderr, "%s: %s\n", name, r->note); return 1; }
			*(r->kind == ROM_SONIC1 ? &j.sonic1 : r->kind == ROM_SONIC2 ? &j.sonic2 : r->kind == ROM_BEAN ? &j.bean : &j.compilation) = r;
		}
		blob_free(&b);
	}
	for (int i = 0; i < 2; i++) if (loop[i][0] >= 0) { j.loop[i][0] = loop[i][0]; j.loop[i][1] = loop[i][1]; }
	if (!build(&j)) { fprintf(stderr, "\n%s\n", j.error); return 1; }
	if (!file_write(out, j.rom)) { fprintf(stderr, "%s: cannot be written\n", out); return 1; }
	printf("%s: %.1f MB\n", out, j.rom.n / 1048576.);
	return 0;
}
