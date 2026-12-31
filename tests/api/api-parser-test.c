/*
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include <stdio.h>
#include <string.h>

#include "config_components.h"

#include "api-parser.h"

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s <amr|dra|vc1>\n", argv[0]);
        return 1;
    }
#if CONFIG_AMR_PARSER
    if (!strcmp(argv[1], "amr"))
        return test_amr_parser();
#endif
#if CONFIG_DRA_PARSER
    if (!strcmp(argv[1], "dra"))
        return test_dra_parser();
#endif
#if CONFIG_VC1_PARSER
    if (!strcmp(argv[1], "vc1"))
        return test_vc1_parser();
#endif
    fprintf(stderr, "unknown parser test: %s\n", argv[1]);
    return 1;
}
