#!/usr/bin/env bash
# qmake 包装:输出里出现 "Failure to find" 直接判失败(供 package*.sh source)。
#
# 该告警意味着 .pro/.pri 的 HEADERS/SOURCES 路径写错——qmake 会把不存在的
# 文件拆成"目录 + 文件名"两段,于是每项引出一个不存在的 common/xxx.h。
# 只告警不失败时构建照样通过,但增量构建拿不到这些头的依赖,改了接口头
# 不重编,问题沉到产物里。用法与 qmake 相同:qmake_checked ../xxx.pro
qmake_checked() {
    local log
    log="$(mktemp "${TMPDIR:-/tmp}/qmake-checked.XXXXXX")" || return 1
    if ! qmake "$@" > "$log" 2>&1; then
        cat "$log" >&2
        rm -f "$log"
        return 1
    fi
    cat "$log"
    if grep -q "Failure to find" "$log"; then
        echo "::error::qmake 报 Failure to find,检查 .pro/.pri 里的文件路径:$*" >&2
        grep "Failure to find" "$log" >&2
        rm -f "$log"
        return 1
    fi
    rm -f "$log"
}
