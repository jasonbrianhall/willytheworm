#!/bin/bash
python make_assets.py && cl65 -t nes -Oirs -C nrom256.cfg -o willy.nes crt0.s willy.c
