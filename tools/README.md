# Для будущих правок

`fen/fen.ino` получается из `src10.ino` (код) и `page.html` (страница для телефона):

    python3 gen.py

Скрипт добавляет шрифт и сжатую страницу и пишет `fen.ino` рядом, его надо скопировать в `fen/`.
Нужны Python с Pillow и шрифт DejaVu Sans.

`test.cpp`, `t3.cpp`, `sim.cpp`, `plant.h`, `mock/`: проверка прошивки на компьютере с моделью
нагревателя. На фен это не ставится.

    g++ -O1 -U_FORTIFY_SOURCE -std=gnu++17 -w -Imock test.cpp -o test && ./test
