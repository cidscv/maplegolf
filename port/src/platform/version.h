/*
 * The program's version, the git revision that it was built from, and a
 * hash of its code, as WriteVersion.cmake writes them at each build.
 */

#ifndef PORT_PLATFORM_VERSION_H
#define PORT_PLATFORM_VERSION_H

extern const char g_PortVersion[]; // As x.y.z, the project's
extern const char g_PortRevision[]; // A commit, perhaps "-dirty", or "unknown"
// 16 hex digits of a hash of the code built from, the same for any two
// builds from the same code, which online play compares
extern const char g_PortCodeHash[];

#endif
