/*
 * ブリッジ（software/apps/agent/bridge）を子プロセスで動かし、標準入出力をパイプでつなぐ（skjar-agent 用）。
 * 実機では `ssh <PC> skjar-agent-bridge`、PC の窓で試すときは `node .../bridge/src/main.js` など。
 * 子プロセスの標準エラーは、このアプリの標準エラーにそのまま出る。動かせるのは 1 つだけ。
 */
#ifndef SKJAR_AGENT_PROC_H
#define SKJAR_AGENT_PROC_H

#include <stdbool.h>
#include <stddef.h>

/* コマンド（シェルに渡す 1 行）を起動する。起動できたら true */
bool agent_proc_start(const char *command);

/* 子プロセスの標準出力から読む（待たない）。読めたバイト数、まだ何もなければ 0、終わっていたら -1 */
int agent_proc_read(char *buf, size_t size);

/* 子プロセスの標準入力へ書く。書けなければ false */
bool agent_proc_write(const char *data, size_t size);

/* 標準入力を閉じて終わらせる（ブリッジは、入力が閉じると自分で終わる） */
void agent_proc_stop(void);

#endif /* SKJAR_AGENT_PROC_H */
