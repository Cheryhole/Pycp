#ifndef PYCP_FILE_HPP
#define PYCP_FILE_HPP

#include "object/PycpObject.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpMethodTable.hpp"   // MethodEntry / MethodTableFn

#include <fstream>
#include <string>
#include <unordered_map>

namespace Pycp {

// 文件打开模式（参照 Python）
enum class FileMode {
    READ,           // "r"  只读（默认）
    WRITE,          // "w"  写入（覆盖）
    APPEND,         // "a"  追加
    READ_WRITE,     // "r+" 读写
    WRITE_READ,     // "w+" 读写（覆盖）
    APPEND_READ,    // "a+" 读写（追加）
    BINARY          // 二进制模式标志（与上述组合）
};

class File : public Object {
private:
    std::string name_;          // 显示名称（如 "<stdout>"）
    std::string path_;          // 实际文件路径（如 "/dev/stdout"）
    FileMode mode_;             // 打开模式
    bool is_open_;              // 是否已打开
    bool is_binary_;            // 是否二进制模式
    bool owns_stream_;          // 是否拥有流（false 表示 stdin/stdout/stderr 等）
    std::fstream file_;         // 文件流（仅当 owns_stream_ == true 时使用）
    std::istream* in_stream_;   // 外部输入流指针（仅当 owns_stream_ == false）
    std::ostream* out_stream_;  // 外部输出流指针（仅当 owns_stream_ == false）
    Function* write_fn_;        // write 方法对象（懒创建）
    Function* read_fn_;         // read 方法对象（懒创建）
    Function* readline_fn_;     // readline 方法对象（懒创建）
    Function* close_fn_;        // close 方法对象（懒创建）
    Function* readlines_fn_;    // readlines 方法对象（懒创建）

    // 将模式字符串转换为 FileMode 枚举
    static FileMode ParseMode(const std::string& mode_str);
    // 将 FileMode 转换为 std::ios::openmode
    std::ios::openmode ToOpenMode(FileMode mode) const;
    // 检查文件是否打开，若未打开则抛出异常
    void EnsureOpen() const;
    // 检查是否可读
    void EnsureReadable() const;
    // 检查是否可写
    void EnsureWritable() const;

public:
    // 构造函数：路径 + 模式（默认只读），使用路径作为显示名称
    File(const std::string& path, const std::string& mode = "r");
    // 构造函数：路径 + 模式 + 自定义显示名称
    File(const std::string& path, const std::string& mode, const std::string& name);
    // 从已有流构造（用于 stdin/stdout/stderr），使用指定的显示名称
    File(const std::string& name, std::istream* in, std::ostream* out);
    ~File() override;

    // 静态工厂：从已有流构造（用于 stdin/stdout/stderr）
    static File* FromStream(const std::string& name, void* in, void* out);

    // ---------- 公开方法 ----------
    
    // 打开文件（如果已打开则先关闭）
    void open(const std::string& path, const std::string& mode = "r");
    // 关闭文件
    void close();
    // 判断文件是否已关闭
    bool closed() const { return !is_open_; }

    // 读取全部内容（返回 String）
    Object* read();
    // 读取指定字节数（返回 String）
    Object* read(std::size_t size);
    // 读取一行（返回 String）
    Object* readline();
    // 读取所有行（返回 List）
    Object* readlines();
    // 写入内容（返回 None）；flush_after 控制「写后立即刷出底层流」——
    // 公开 write() 方法保持默认 true（写后即刷）；io.print 的内部路径传
    // false，由 flush 参数决定是否刷出。
    Object* write(Object* arg, bool flush_after = true);
    // 刷出底层输出流（对齐 Python file.flush()）；未打开时抛 ValueError。
    void flush();

    // —— 供方法表实现使用（Python io 语义）——
    bool is_closed() const { return !is_open_; }
    bool readable() const;
    bool writable() const;
    bool seekable() const;
    long long seek(long long offset, int whence);
    long long tell();

    // 通用方法分派（见 Object::method_table()）：返回 File 方法表。
    MethodTableFn method_table() const override;

    // ---------- Object 虚方法重写 ----------

    Object* __get_attribute__(const std::string& name) override;
    Object* __string__() override;
    // repr：与 __string__ 同形（文件描述形式）。
    Object* __raw_string__() override;
    // 身份语义：文件对象按指针相等、可哈希、恒为真值。
    Object* __boolean__() override;
    Object* __equal__(Object* other) override;
    Object* __not_equal__(Object* other) override;
    Object* __hash__() override;
    Object* __inspect__() override;
    void foreach_ref(const std::function<void(Object*)>& visit) override;
};

// File(path [, mode]) 的内建构造器（io / os 共用；供 set_type 使用）。
PYCP_API Object* FileConstructor(Object* self, FixedList* args, Map* kwargs);

// File 全部方法（公开方法 write/read/readline/readlines/close/open +
// 全部魔术方法）的唯一权威清单。类型类注册与实例 __inspect__ 均从它派生。
const std::vector<MethodEntry>& File_method_table();

// 运行时唯一的 File 类型类：首次调用时创建（含类型类登记）并 root，
// 此后返回同一对象。io.File 与 os.File 均绑定此对象（同一别名）。
// 返回 Borrowed。
PYCP_API Class* FileTypeClass();

// 类型萃取特化：File（可变）。
template <> struct TypeTraits<File> {
	static constexpr PycpTypeId   id            = PycpTypeId::File;
	static constexpr PycpTypeFlag flags         = PycpTypeFlag::Mutable;
	static constexpr PycpTypeFlag subclass_flag = PycpTypeFlag::None;
};

} // namespace Pycp

#endif // PYCP_FILE_HPP