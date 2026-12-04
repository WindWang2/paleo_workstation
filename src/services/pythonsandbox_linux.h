// 层：数据
#pragma once
#include "services/pythonsandbox.h"
#include <QString>
namespace paleo::python {
SandboxResult runLinuxSandbox(const SandboxRequest &original);
// 空串表示锁定快照的哈希已命中。否则是 bwrap/systemd/libseccomp/哈希的具体原因。
QString linuxSandboxReadinessCode();
}
