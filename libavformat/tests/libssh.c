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

#include "libavformat/libssh.c"

static void test_decode_path(const char *in)
{
    char path[MAX_URL_SIZE];
    int ret;

    av_strlcpy(path, in, sizeof(path));
    ret = libssh_decode_path(path, sizeof(path));
    if (ret < 0)
        printf("\"%s\" -> rejected\n", in);
    else
        printf("\"%s\" -> \"%s\"\n", in, path);
}

int main(void)
{
    test_decode_path("");
    test_decode_path("/plain/path.mkv");
    test_decode_path("/My%20Movie.mkv");
    test_decode_path("/My%2520Movie.mkv");
    test_decode_path("/a+b.mkv");
    test_decode_path("/100%zz.mkv");
    test_decode_path("/trailing%2");
    test_decode_path("/x%2Fy%2fz");
    test_decode_path("/a%00b.mkv");
    test_decode_path("%00");
    return 0;
}
