// ---------------------------------------------------------------------
// AOT 回溯帧 TLS 的单一运行时实体。
// 与 scopes::Stack() 同理，在运行时 TU 中导出定义，避免 Windows PE/COFF
// 跨 DLL 产生多份 thread_local 副本（见 PycpAotSupport.hpp）。
// ---------------------------------------------------------------------
#include "abi/PycpAotSupport.hpp"

namespace Pycp::AotSupport::detail {

PYCP_API std::vector<Exception::TraceFrame>& LiveFrames() {
	static thread_local std::vector<Exception::TraceFrame> frames;
	return frames;
}

PYCP_API std::vector<Exception::TraceFrame>& PendingFrames() {
	static thread_local std::vector<Exception::TraceFrame> frames;
	return frames;
}

} // namespace Pycp::AotSupport::detail
