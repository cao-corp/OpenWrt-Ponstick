# SPDX-License-Identifier: GPL-2.0-only
# src/olt_image/tool.mk — `omng olt_image follow [--wait] | sink [--target URL]` (W1451 FWC): an OLT-pushed image taken out of the
# module while it arrives, from omcid's stream (src/omcid/omcid_swstream.h; the wire format and the follower's verdict:
# src/common/omng_oltimg.h — ONE copy, omcid links it too). Included by the top Makefile; the applet is linked into omng by
# src/omng/tool.mk. Its one test is omcid's (test/omcid_test_swdl.c t_swdl_stream_*: the same follower code read through a socket).
OMNG_SRC_olt_image := src/olt_image/olt_image.c src/common/omng_oltimg.c
