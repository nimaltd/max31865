/**
 * @file        max31865_version.h
 * @brief       The version of max31865, written by libNIMA from libnima.yml.
 *
 * Change version: in libnima.yml, not this file. libNIMA writes it again on every
 * install, and its editor whenever it saves libnima.yml.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MAX31865_VERSION_H
#define MAX31865_VERSION_H

#define MAX31865_VERSION_MAJOR      2
#define MAX31865_VERSION_MINOR      0
#define MAX31865_VERSION_PATCH      0

/** The version as one number, for #if MAX31865_VERSION >= MAX31865_VERSION_OF(1, 2, 0). */
#define MAX31865_VERSION_OF(major, minor, patch)  ((major) * 65536UL + (minor) * 256UL + (patch))
#define MAX31865_VERSION            MAX31865_VERSION_OF(MAX31865_VERSION_MAJOR, MAX31865_VERSION_MINOR, MAX31865_VERSION_PATCH)

/** The version as text, such as "1.2.0", made from the three numbers. */
#define MAX31865_VERSION_STRING     MAX31865_VERSION_TEXT(MAX31865_VERSION_MAJOR) "." \
                                    MAX31865_VERSION_TEXT(MAX31865_VERSION_MINOR) "." \
                                    MAX31865_VERSION_TEXT(MAX31865_VERSION_PATCH)
#define MAX31865_VERSION_TEXT(x)    MAX31865_VERSION_TEXT_(x)
#define MAX31865_VERSION_TEXT_(x)   #x

#endif /* MAX31865_VERSION_H */
