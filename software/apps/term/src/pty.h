/*
 * 子のシェルを、疑似端末の向こうで動かす。
 *   Linux  ：forkpty。TERM=xterm-256color、ログインシェルとして起動し、ホームのフォルダから始める。
 *   Windows：ConPTY（Windows 10 1809 から）。PC の窓で試すため。初めは %COMSPEC%（cmd.exe）。
 * 同時に 1 つだけ。
 */
#ifndef SKJAR_TERM_PTY_H
#define SKJAR_TERM_PTY_H

#include <stdbool.h>
#include <stddef.h>

/* shell：動かすコマンド（NULL か空なら、ユーザーのシェル）。Linux では空白で区切って引数にする
 * （引用符は使えない）。うまく動けば true */
bool pty_start(const char *shell, int cols, int rows);

/* 届いた出力を読む（待たない）。読んだバイト数を返す（0 なら何も来ていない） */
size_t pty_read(char *buf, size_t size);

void pty_write(const char *data, size_t len);

/* 子が終わっていれば true（終わったあと、残りの出力は pty_read で読める） */
bool pty_exited(void);

/* 子を終わらせて、後始末をする */
void pty_stop(void);

#endif /* SKJAR_TERM_PTY_H */
