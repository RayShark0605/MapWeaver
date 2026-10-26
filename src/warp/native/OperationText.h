#pragma once

#include "warp/OperationBridge.h"

namespace mapweaver
{
namespace detail
{
/**
 * @brief 在当前原域中解释原PROJ的慢速double字段，不替代其短字符串快路径。
 * @param data 借用的原始字节区间，允许非终止字符串；numBytes为0时允许空指针。
 * @param numBytes 实际字节数；内嵌零与尾随字符不能被strlen隐式截断。
 * @param valueOut 与受测原库兼容的解释结果；正常语法失败写0，工作失败保持原数值。
 * @param validOut 正常语法成功为true；入口在非空指针上先写false。
 * @return 原Scope首失败，或Ok；Ok不代表语法一定有效。
 * @details 明确计量的临时副本在返回前真实释放；不调用CRT strtod/errno，不改locale或舍入模式。
 * 当前字段归约绑定受测Windows原流；其他平台/标准库与真实PROJ接线不能由该组件证据代签。
 * 仅为私有原语，CRT拥有/停止区段与真实后端接线仍须另行准入，不安装到公开SDK。
 */
OperationStatus ParseOperationSlowDouble(const char* data, std::size_t numBytes, double* valueOut, bool* validOut) noexcept;

/**
 * @brief 向调用者缓冲格式化十进制int，末尾含终止符，不使用拥有型stream。
 * @param value 原始整数，不隐式改变单位或数值。
 * @param output 非空调用者字节缓冲；本同步调用不保留其指针。
 * @param capacity 容量包含终止符；失败不改output，非空numBytesOut先写0。
 * @param numBytesOut 成功长度不含终止符。
 * @return 原Scope首失败；容量不足为ResourceExhausted，缺Scope不创建隐含上下文。
 */
OperationStatus FormatOperationInteger(int value, char* output, std::size_t capacity, std::size_t* numBytesOut) noexcept;

/**
 * @brief 按原general精度/线程舍入模式格式化binary64，保留原15到14回退。
 * @param value 原始double；适用非有限位模式须按固定库另作对照。
 * @param precision 原请求精度；负数采用原6，0采用1，极大值以精确有限位数归约。
 * @param output 非空调用者字节缓冲；本同步调用不保留其指针。
 * @param capacity 容量包含终止符；先在固定栈缓冲完成，失败不发布部分文本。
 * @param numBytesOut 成功长度不含终止符；非空指针在入口先写0。
 * @return 原Scope首失败；容量不足为ResourceExhausted，缺Scope为InvalidArgument。
 * @details 不修改宿主模式或locale，不传播C++17类型或拥有型对象；非GUI私有原语。
 */
OperationStatus FormatOperationDouble(double value, int precision, char* output, std::size_t capacity, std::size_t* numBytesOut) noexcept;
} // namespace detail
} // namespace mapweaver
