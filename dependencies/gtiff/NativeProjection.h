#pragma once

#ifdef __cplusplus
extern "C"
{
#endif
    /** 操作期间借用同版本 PROJ 的独立 PJ_CONTEXT，不接管所有权；仅当前线程，支持嵌套恢复。
     * 回调结束前释放作用域专属的 OGR EPSG/WKT 缓存；普通 GDAL 调用继续用其原有路径及缓存。
     * -1 为缓存资源不足，-2 为输入/未预期异常，非负为私有回调状态。 */
    int MapWeaverPrivateGtiffWithProjection(void* approvedProjContext, int (*Run)(void* cookie), void* cookie);
#ifdef __cplusplus
}
#endif
