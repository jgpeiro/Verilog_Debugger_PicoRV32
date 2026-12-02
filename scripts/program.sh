#!/bin/sh
# Loads the bitstream into the Tang Primer 20K over its USB-JTAG (BL702): SRAM by default, --flash to keep it.
# usage: scripts/program.sh [file.fs] [--flash]
FS=${1:-build/pnr/vdbg.fs}
if [ "$2" = "--flash" ]; then exec openFPGALoader -b tangprimer20k -f "$FS"; fi
exec openFPGALoader -b tangprimer20k "$FS"
