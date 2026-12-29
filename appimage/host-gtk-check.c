//==========================================================================
// Name:            host-gtk-check.c
//
// Purpose:         Run by the AppImage's AppRun before FreeDV, to decide
//                  whether FreeDV can use the system's GTK (and the rest of
//                  its stack) instead of the one bundled in the AppImage.
//
//                  Usage: host-gtk-check <dir>, where <dir> holds the files
//                  split-gtk.sh writes when the AppImage is made:
//
//                  - host-libs.txt: the libraries FreeDV needs from the
//                    system (one soname per line);
//                  - host-symbols.txt: the symbols FreeDV uses from them;
//                  - min-versions.txt: "gtk X.Y.Z" and "glib X.Y.Z", the
//                    versions FreeDV was built with.
//
//                  Succeeds, printing the system's GTK and GLib versions,
//                  if every library loads, every symbol is there and GTK
//                  and GLib are no older than FreeDV's; otherwise fails,
//                  printing why. It's run without the AppImage's libraries
//                  on its search path, so it only ever sees the system's.
//
// License:
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU Lesser General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
//  License for more details.
//
//  You should have received a copy of the GNU Lesser General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//==========================================================================

#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

static FILE* openIn(const char* dir, const char* name)
{
    char path[4096];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE* f = fopen(path, "r");
    if (f == NULL)
    {
        printf("can't read %s\n", path);
    }
    return f;
}

// Reads the next line, without its line ending; 0 at the end.
static int readLine(FILE* f, char* buf, size_t len)
{
    while (fgets(buf, (int)len, f) != NULL)
    {
        buf[strcspn(buf, "\r\n")] = '\0';
        if (buf[0] != '\0')
        {
            return 1;
        }
    }
    return 0;
}

static int versionAtLeast(unsigned major, unsigned minor, unsigned micro, unsigned wantMajor, unsigned wantMinor, unsigned wantMicro)
{
    if (major != wantMajor) return major > wantMajor;
    if (minor != wantMinor) return minor > wantMinor;
    return micro >= wantMicro;
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        printf("usage: %s <dir>\n", argv[0]);
        return 2;
    }
    const char* dir = argv[1];
    char line[1024];

    // Every library FreeDV needs from the system, loaded (with all of their
    // own dependencies, from the system) and with every symbol resolved now
    // rather than when first used, so that anything missing shows here.
    FILE* f = openIn(dir, "host-libs.txt");
    if (f == NULL) return 1;
    while (readLine(f, line, sizeof(line)))
    {
        if (dlopen(line, RTLD_NOW | RTLD_GLOBAL) == NULL)
        {
            printf("%s\n", dlerror());
            fclose(f);
            return 1;
        }
    }
    fclose(f);

    // And every symbol FreeDV uses from them (e.g. one added to a library
    // after the version a system has).
    f = openIn(dir, "host-symbols.txt");
    if (f == NULL) return 1;
    while (readLine(f, line, sizeof(line)))
    {
        if (dlsym(RTLD_DEFAULT, line) == NULL)
        {
            printf("%s isn't in the system's libraries\n", line);
            fclose(f);
            return 1;
        }
    }
    fclose(f);

    unsigned wantGtk[3] = {0, 0, 0};
    unsigned wantGlib[3] = {0, 0, 0};
    f = openIn(dir, "min-versions.txt");
    if (f == NULL) return 1;
    while (readLine(f, line, sizeof(line)))
    {
        unsigned v[3];
        if (sscanf(line, "gtk %u.%u.%u", &v[0], &v[1], &v[2]) == 3)
        {
            memcpy(wantGtk, v, sizeof(v));
        }
        else if (sscanf(line, "glib %u.%u.%u", &v[0], &v[1], &v[2]) == 3)
        {
            memcpy(wantGlib, v, sizeof(v));
        }
    }
    fclose(f);

    // (The libraries are loaded by now, with FreeDV's own GTK among them.)
    unsigned (*gtkMajor)(void) = (unsigned (*)(void))dlsym(RTLD_DEFAULT, "gtk_get_major_version");
    unsigned (*gtkMinor)(void) = (unsigned (*)(void))dlsym(RTLD_DEFAULT, "gtk_get_minor_version");
    unsigned (*gtkMicro)(void) = (unsigned (*)(void))dlsym(RTLD_DEFAULT, "gtk_get_micro_version");
    const unsigned* glibMajor = (const unsigned*)dlsym(RTLD_DEFAULT, "glib_major_version");
    const unsigned* glibMinor = (const unsigned*)dlsym(RTLD_DEFAULT, "glib_minor_version");
    const unsigned* glibMicro = (const unsigned*)dlsym(RTLD_DEFAULT, "glib_micro_version");
    if (!gtkMajor || !gtkMinor || !gtkMicro || !glibMajor || !glibMinor || !glibMicro)
    {
        printf("no GTK 3 and GLib among the system's libraries\n");
        return 1;
    }

    unsigned gtk[3] = {gtkMajor(), gtkMinor(), gtkMicro()};
    unsigned glib[3] = {*glibMajor, *glibMinor, *glibMicro};
    if (gtk[0] != 3 ||
        !versionAtLeast(gtk[0], gtk[1], gtk[2], wantGtk[0], wantGtk[1], wantGtk[2]) ||
        !versionAtLeast(glib[0], glib[1], glib[2], wantGlib[0], wantGlib[1], wantGlib[2]))
    {
        printf("the system's GTK %u.%u.%u and GLib %u.%u.%u are older than FreeDV's (GTK %u.%u.%u, GLib %u.%u.%u)\n",
            gtk[0], gtk[1], gtk[2], glib[0], glib[1], glib[2],
            wantGtk[0], wantGtk[1], wantGtk[2], wantGlib[0], wantGlib[1], wantGlib[2]);
        return 1;
    }

    printf("GTK %u.%u.%u, GLib %u.%u.%u\n", gtk[0], gtk[1], gtk[2], glib[0], glib[1], glib[2]);
    return 0;
}
