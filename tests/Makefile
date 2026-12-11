CFLAGS = -Wall -O1 -g -fsanitize=address,undefined

test:
	$(CC) $(CFLAGS) -I../source test_app.c ../source/analysis.c ../source/config.c ../source/dlcheck.c ../source/camera.c ../source/eq.c ../source/artcolor.c -lm -o test_app
	$(CC) $(CFLAGS) -I../source/bt test_bt.c ../source/bt/bt.c ../source/bt/cover.c ../source/bt/sbc.c ../source/bt/bits.c -o test_bt
	$(CC) $(CFLAGS) -Istub -I../source test_visuals.c ../source/visuals.c ../source/palette.c ../source/vis_*.c ../source/analysis.c ../source/artcolor.c -lm -o test_visuals
	./test_app
	./test_bt
	./test_visuals

.PHONY: test
