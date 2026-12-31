#pragma once

// ---------------------------------------------------------------------------
// Build identity.
//
// Bump this whenever a build is shipped to anyone. It is written to aimp.log
// on startup and shown in the status console, which is the fastest way to
// settle "are we both running the same build?" -- a question that has already
// cost a debugging session.
//
// Keep it in step with the zip name produced by tools/package.ps1.
// ---------------------------------------------------------------------------

#define AIMP_VERSION_MAJOR 0
#define AIMP_VERSION_MINOR 10
#define AIMP_VERSION_PATCH 40

#define AIMP_STRINGIFY2(x) #x
#define AIMP_STRINGIFY(x)  AIMP_STRINGIFY2(x)

#define AIMP_VERSION_STRING \
    AIMP_STRINGIFY(AIMP_VERSION_MAJOR) "." \
    AIMP_STRINGIFY(AIMP_VERSION_MINOR) "." \
    AIMP_STRINGIFY(AIMP_VERSION_PATCH)

#define AIMP_BUILD_STAMP __DATE__ " " __TIME__








