#include "WarpValidation.h"
#include "budget/BudgetLedger.h"
#include "resources/ResourceBundle.h"
#include "resources/DatabaseVfs.h"
#include "../support/AllocationProbe.h"
#include <gdal.h>
#include <gdal_frmts.h>
#include <gdalwarper.h>
#include <cpl_conv.h>
#include <cpl_string.h>
#include <proj.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

static_assert(__cplusplus == 201703L, "Validation bridge must actually compile as C++17");

using mapweaver::detail::BudgetLedger;
using mapweaver::detail::ResourceBundle;
using mapweaver::detail::DatabaseVfs;
using mapweaver::detail::AllocationLease;

struct WarpValidationOperation
{
    explicit WarpValidationOperation(const WarpValidationOptions& options)
        : options(options), ledger(options.numBudgetBytes), probe(ledger), context(nullptr, proj_context_destroy)
    {
        probe.SetFailAt(options.failAtNativeAllocation);
    }
    WarpValidationOptions options;
    BudgetLedger ledger;
    warp_validation::AllocationProbe probe;
    std::shared_ptr<const ResourceBundle> bundle;
    std::unique_ptr<DatabaseVfs> databaseVfs;
    std::unique_ptr<PJ_CONTEXT, decltype(&proj_context_destroy)> context;
    std::atomic<int> stop{0};
    std::atomic<bool> running{false};
    std::mutex terminalMutex;
    bool terminalDecided = false;
    uint64_t numDenied = 0;
};

namespace
{
void Checkpoint(WarpValidationOperation& operation, const WarpCheckpoint checkpoint)
{
    if (operation.options.checkpoint != nullptr)
    {
        operation.options.checkpoint(operation.options.checkpointData, checkpoint);
    }
}
const char* DenyFinder(PJ_CONTEXT*, const char*, void*)
{
    return "warp-validation-denied-resource";
}
PROJ_FILE_HANDLE* DenyOpen(PJ_CONTEXT*, const char*, PROJ_OPEN_ACCESS, void* userData)
{
    static_cast<WarpValidationOperation*>(userData)->numDenied++;
    return nullptr;
}
size_t DenyRead(PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*, size_t, void*)
{
    return 0;
}
size_t DenyWrite(PJ_CONTEXT*, PROJ_FILE_HANDLE*, const void*, size_t, void*)
{
    return 0;
}
int DenySeek(PJ_CONTEXT*, PROJ_FILE_HANDLE*, long long, int, void*)
{
    return 0;
}
unsigned long long DenyTell(PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*)
{
    return 0;
}
void DenyClose(PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*)
{
}
int DenyExists(PJ_CONTEXT*, const char*, void*)
{
    return 0;
}
int DenyMkdir(PJ_CONTEXT*, const char*, void*)
{
    return 0;
}
int DenyUnlink(PJ_CONTEXT*, const char*, void*)
{
    return 0;
}
int DenyRename(PJ_CONTEXT*, const char*, const char*, void*)
{
    return 0;
}

bool ValidBuffer(const void* pointer, const uint32_t width, const uint32_t height, const size_t stride, const size_t capacity)
{
    return pointer != nullptr && reinterpret_cast<uintptr_t>(pointer) % alignof(float) == 0 && width > 0 && height > 0 && width <= 256 && height <= 128 && stride >= static_cast<size_t>(width) * 4 * sizeof(float) && stride % alignof(float) == 0 && stride <= std::numeric_limits<size_t>::max() / height && stride * height <= capacity;
}
bool ValidSpec(const WarpCaseSpec& spec)
{
    const auto finite = [](const double value)
    {
        return std::isfinite(value);
    };
    return std::all_of(spec.affine, spec.affine + 6, finite) && std::all_of(spec.sourceToWorld, spec.sourceToWorld + 6, finite) && std::all_of(spec.targetToWorld, spec.targetToWorld + 6, finite) && std::isfinite(spec.numWarpMemoryBytes) && spec.numWarpMemoryBytes >= 0.0 && spec.geometry >= WarpIdentity && spec.geometry <= WarpProj && spec.sampling >= WarpNearest && spec.sampling <= WarpAverage && spec.useGdalValidityMask <= 1 && spec.probeMissingResource <= 1;
}
WarpValidationStatus StopStatus(const WarpValidationOperation& operation)
{
    const auto reason = operation.stop.load();
    return reason == WarpStopCanceled ? WarpCanceled : (reason == WarpStopDeadline ? WarpDeadlineExceeded : WarpOk);
}
void Apply(const double* affine, const double column, const double row, double& x, double& y)
{
    x = affine[0] + affine[1] * column + affine[2] * row;
    y = affine[3] + affine[4] * column + affine[5] * row;
}
bool ApplyInverse(const double* affine, const double x, const double y, double& column, double& row)
{
    const double determinant = affine[1] * affine[5] - affine[2] * affine[4];
    if (determinant == 0.0 || !std::isfinite(determinant))
    {
        return false;
    }
    column = ((x - affine[0]) * affine[5] - (y - affine[3]) * affine[2]) / determinant;
    row = ((y - affine[3]) * affine[1] - (x - affine[0]) * affine[4]) / determinant;
    return std::isfinite(column) && std::isfinite(row);
}
struct TransformState
{
    WarpValidationOperation& operation;
    const WarpCaseSpec& spec;
    WarpObservation& observation;
    PJ* projection;
};

int Transform(void* userData, const int destinationToSource, const int numPoints, double* x, double* y, double*, int* success)
{
    auto& state = *static_cast<TransformState*>(userData);
    state.observation.numTransformerCalls++;
    state.observation.numTransformedPoints += static_cast<uint64_t>(numPoints);
    Checkpoint(state.operation, WarpTransformEntered);
    if (StopStatus(state.operation) != WarpOk)
    {
        std::fill(success, success + numPoints, 0);
        return 0;
    }
    for (int index = 0; index < numPoints; index++)
    {
        const double column = x[index];
        const double row = y[index];
        success[index] = 1;
        if (state.spec.geometry == WarpAffine)
        {
            if (destinationToSource)
            {
                Apply(state.spec.affine, column, row, x[index], y[index]);
            }
            else
            {
                success[index] = ApplyInverse(state.spec.affine, column, row, x[index], y[index]);
            }
        }
        else if (state.spec.geometry == WarpQuadraticColumns)
        {
            x[index] = destinationToSource ? 2.0 * column * column : std::sqrt(column / 2.0);
        }
        else if (state.spec.geometry == WarpProj)
        {
            double worldX = 0.0;
            double worldY = 0.0;
            if (destinationToSource)
            {
                Apply(state.spec.targetToWorld, column, row, worldX, worldY);
                const auto coordinate = proj_trans(state.projection, PJ_FWD, proj_coord(worldY, worldX, 0.0, 0.0));
                success[index] = ApplyInverse(state.spec.sourceToWorld, coordinate.xy.x, coordinate.xy.y, x[index], y[index]);
            }
            else
            {
                Apply(state.spec.sourceToWorld, column, row, worldX, worldY);
                const auto coordinate = proj_trans(state.projection, PJ_INV, proj_coord(worldX, worldY, 0.0, 0.0));
                success[index] = ApplyInverse(state.spec.targetToWorld, coordinate.xy.y, coordinate.xy.x, x[index], y[index]);
            }
        }
        success[index] = success[index] && std::isfinite(x[index]) && std::isfinite(y[index]);
    }
    return 1;
}
int Progress(double, const char*, void* userData)
{
    auto& state = *static_cast<TransformState*>(userData);
    state.observation.numProgressCalls++;
    Checkpoint(state.operation, WarpProgressEntered);
    return StopStatus(state.operation) == WarpOk;
}
CPLErr BeforeChunk(void*, void* userData)
{
    auto& state = *static_cast<TransformState*>(userData);
    state.observation.numKernelChunks++;
    Checkpoint(state.operation, WarpKernelEntered);
    return StopStatus(state.operation) == WarpOk ? CE_None : CE_Failure;
}
struct DatasetCloser
{
    void operator()(void* dataset) const
    {
        GDALClose(dataset);
    }
};
using Dataset = std::unique_ptr<void, DatasetCloser>;
using ProjObject = std::unique_ptr<PJ, decltype(&proj_destroy)>;
struct PendingPixels
{
    AllocationLease lease;
    std::vector<float> pixels;
};

WarpValidationStatus RunBackend(WarpValidationOperation& operation, const WarpCaseSpec& spec, const WarpImageView& source, WarpOutputView& output, WarpObservation& observation, PendingPixels& pending)
{
    if (spec.probeMissingResource)
    {
        const ProjObject missing(proj_create(operation.context.get(), "+proj=hgridshift +grids=warp-validation-missing-grid.gsb"), proj_destroy);
        return WarpBackendFailure;
    }
    // 这里只预留具名图像/工作副本；CPL、STL、PROJ及初始化覆盖在后续任务单列，不能声称全量封顶。
    const uint64_t numSourceBytes = static_cast<uint64_t>(source.width) * source.height * 5 * sizeof(float);
    const uint64_t numTargetBytes = static_cast<uint64_t>(output.width) * output.height * 5 * sizeof(float);
    const uint64_t numImageBytes = numSourceBytes + (MAPWEAVER_WARP_ADAPTED ? 0 : numSourceBytes + numTargetBytes);
    const auto reserved = operation.ledger.TryReserve(numImageBytes);
    if (!reserved.IsSuccess())
    {
        return WarpResourceExhausted;
    }
    const auto outputReservation = operation.ledger.TryReserve(numTargetBytes);
    if (!outputReservation.IsSuccess())
    {
        return WarpResourceExhausted;
    }
    pending.lease = *outputReservation.GetValue();
    observation.peakBytes = operation.ledger.GetUsedBytes();
    static std::once_flag memRegistration;
    std::call_once(memRegistration, []
    {
        GDALRegister_MEM();
    });
    const auto driver = GDALGetDriverByName("MEM");
    Dataset sourceDataset(GDALCreate(driver, "", static_cast<int>(source.width), static_cast<int>(source.height), 5, GDT_Float32, nullptr));
    Dataset targetDataset(GDALCreate(driver, "", static_cast<int>(output.width), static_cast<int>(output.height), 5, GDT_Float32, nullptr));
    if (!sourceDataset || !targetDataset)
    {
        return WarpBackendFailure;
    }
    std::vector<float> input(static_cast<size_t>(source.width) * source.height * 5, 0.0f);
    for (uint32_t row = 0; row < source.height; row++)
    {
        const auto* pixels = reinterpret_cast<const float*>(reinterpret_cast<const unsigned char*>(source.rgba) + row * source.strideBytes);
        for (uint32_t column = 0; column < source.width; column++)
        {
            const size_t index = static_cast<size_t>(row) * source.width + column;
            const bool valid = source.validity[index] != 0;
            for (size_t channel = 0; channel < 5; channel++)
            {
                input[index * 5 + channel] = valid ? (channel < 4 ? pixels[column * 4 + channel] : 1.0f) : (spec.useGdalValidityMask ? -9999.0f : 0.0f);
            }
        }
    }
    for (int channel = 0; channel < 5; channel++)
    {
        if (GDALRasterIO(GDALGetRasterBand(sourceDataset.get(), channel + 1), GF_Write, 0, 0, static_cast<int>(source.width), static_cast<int>(source.height), input.data() + channel, static_cast<int>(source.width), static_cast<int>(source.height), GDT_Float32, 5 * sizeof(float), static_cast<int>(source.width * 5 * sizeof(float))) != CE_None)
        {
            return WarpBackendFailure;
        }
    }
    ProjObject projection(nullptr, proj_destroy);
    if (spec.geometry == WarpProj)
    {
        ProjObject geographic(proj_create(operation.context.get(), "EPSG:4326"), proj_destroy);
        ProjObject projected(proj_create(operation.context.get(), "EPSG:3857"), proj_destroy);
        const char* selection[]{"ALLOW_BALLPARK=NO", "ONLY_BEST=YES", nullptr};
        projection.reset(proj_create_crs_to_crs_from_pj(operation.context.get(), geographic.get(), projected.get(), nullptr, selection));
        if (!projection)
        {
            return WarpBackendFailure;
        }
        const auto coordinate = proj_trans(projection.get(), PJ_FWD, proj_coord(34.0, 12.0, 0.0, 0.0));
        observation.probeNativeFirst = 34.0;
        observation.probeNativeSecond = 12.0;
        observation.probeProjectedX = coordinate.xy.x;
        observation.probeProjectedY = coordinate.xy.y;
    }
    TransformState state{operation, spec, observation, projection.get()};
    const auto options = std::unique_ptr<GDALWarpOptions, decltype(&GDALDestroyWarpOptions)>(GDALCreateWarpOptions(), GDALDestroyWarpOptions);
    options->hSrcDS = sourceDataset.get();
    options->hDstDS = targetDataset.get();
    options->nBandCount = 5;
    options->panSrcBands = static_cast<int*>(CPLMalloc(5 * sizeof(int)));
    options->panDstBands = static_cast<int*>(CPLMalloc(5 * sizeof(int)));
    for (int channel = 0; channel < 5; channel++)
    {
        options->panSrcBands[channel] = channel + 1;
        options->panDstBands[channel] = channel + 1;
    }
    if (spec.useGdalValidityMask)
    {
        GDALWarpInitSrcNoDataReal(options.get(), -9999.0);
        options->papszWarpOptions = CSLSetNameValue(options->papszWarpOptions, "UNIFIED_SRC_NODATA", "YES");
    }
    options->eWorkingDataType = GDT_Float32;
    options->eResampleAlg = spec.sampling == WarpNearest ? GRA_NearestNeighbour : (spec.sampling == WarpBilinear ? GRA_Bilinear : GRA_Average);
    options->dfWarpMemoryLimit = spec.numWarpMemoryBytes;
    options->pfnTransformer = Transform;
    options->pTransformerArg = &state;
    options->pfnProgress = Progress;
    options->pProgressArg = &state;
    options->pfnPreWarpChunkProcessor = BeforeChunk;
    options->pPreWarpProcessorArg = &state;
    options->papszWarpOptions = CSLSetNameValue(options->papszWarpOptions, "NUM_THREADS", "1");
    options->papszWarpOptions = CSLSetNameValue(options->papszWarpOptions, "INIT_DEST", "0");
    options->papszWarpOptions = CSLSetNameValue(options->papszWarpOptions, "SAMPLE_GRID", "YES");
    if (spec.useConvenienceFunction)
    {
        double transform[]{0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
        if (GDALSetGeoTransform(sourceDataset.get(), transform) != CE_None || GDALSetGeoTransform(targetDataset.get(), transform) != CE_None || GDALReprojectImage(sourceDataset.get(), "", targetDataset.get(), "", options->eResampleAlg, spec.convenienceMemoryArgument, 0.0, Progress, &state, options.get()) != CE_None)
        {
            return WarpBackendFailure;
        }
    }
    else
    {
        const auto warp = std::unique_ptr<void, decltype(&GDALDestroyWarpOperation)>(GDALCreateWarpOperation(options.get()), GDALDestroyWarpOperation);
        if (!warp)
        {
            return WarpBackendFailure;
        }
        observation.effectiveWarpMemoryBytes = static_cast<GDALWarpOperation*>(warp.get())->GetOptions()->dfWarpMemoryLimit;
        if (GDALChunkAndWarpImage(warp.get(), 0, 0, static_cast<int>(output.width), static_cast<int>(output.height)) != CE_None)
        {
            return StopStatus(operation) != WarpOk ? StopStatus(operation) : WarpBackendFailure;
        }
    }
    pending.pixels.resize(static_cast<size_t>(output.width) * output.height * 5);
    for (int channel = 0; channel < 5; channel++)
    {
        if (GDALRasterIO(GDALGetRasterBand(targetDataset.get(), channel + 1), GF_Read, 0, 0, static_cast<int>(output.width), static_cast<int>(output.height), pending.pixels.data() + channel, static_cast<int>(output.width), static_cast<int>(output.height), GDT_Float32, 5 * sizeof(float), static_cast<int>(output.width * 5 * sizeof(float))) != CE_None)
        {
            return WarpBackendFailure;
        }
    }
    return WarpOk;
}
void CommitPixels(const PendingPixels& pending, WarpOutputView& output)
{
    std::memset(output.rgba, 0, output.strideBytes * output.height);
    for (uint32_t row = 0; row < output.height; row++)
    {
        auto* pixels = reinterpret_cast<float*>(reinterpret_cast<unsigned char*>(output.rgba) + row * output.strideBytes);
        for (uint32_t column = 0; column < output.width; column++)
        {
            const size_t index = static_cast<size_t>(row) * output.width + column;
            std::copy_n(pending.pixels.data() + index * 5, 4, pixels + column * 4);
            output.coverage[index] = pending.pixels[index * 5 + 4];
        }
    }
}
} // namespace

extern "C" WarpValidationStatus WarpValidationCreate(const WarpValidationOptions* options, WarpValidationOperation** operation)
{
    if (operation == nullptr)
    {
        return WarpInvalidInput;
    }
    *operation = nullptr;
    if (options == nullptr || options->resourceDirectoryUtf8 == nullptr || options->numBudgetBytes == 0 || options->isAdapted != MAPWEAVER_WARP_ADAPTED)
    {
        return WarpInvalidInput;
    }
    try
    {
        auto result = std::make_unique<WarpValidationOperation>(*options);
        mapweaver::ResourceLocations locations;
        locations.resourceDirectory = options->resourceDirectoryUtf8;
        const auto bundle = ResourceBundle::Open(locations, result->ledger);
        if (!bundle.IsSuccess())
        {
            return bundle.GetStatus().GetCode() == mapweaver::StatusCode::ResourceExhausted ? WarpResourceExhausted : WarpInvalidInput;
        }
        result->bundle = *bundle.GetValue();
        result->databaseVfs = std::make_unique<DatabaseVfs>(result->bundle);
        result->context.reset(proj_context_create());
        if (!result->context || !result->databaseVfs->IsRegistered())
        {
            return WarpBackendFailure;
        }
        proj_context_set_enable_network(result->context.get(), 0);
        proj_context_set_file_finder(result->context.get(), DenyFinder, result.get());
        const PROJ_FILE_API fileApi{1, DenyOpen, DenyRead, DenyWrite, DenySeek, DenyTell, DenyClose, DenyExists, DenyMkdir, DenyUnlink, DenyRename};
        if (!proj_context_set_fileapi(result->context.get(), &fileApi, result.get()))
        {
            return WarpBackendFailure;
        }
        proj_context_set_sqlite3_vfs_name(result->context.get(), result->databaseVfs->GetName());
        if (!proj_context_set_database_path(result->context.get(), "mapweaver-proj.db", nullptr, nullptr))
        {
            return WarpBackendFailure;
        }
        result->options.resourceDirectoryUtf8 = nullptr;
        *operation = result.release();
        return WarpOk;
    }
    catch (const std::bad_alloc&)
    {
        return WarpResourceExhausted;
    }
    catch (...)
    {
        return WarpBackendFailure;
    }
}
extern "C" WarpValidationStatus WarpValidationRun(WarpValidationOperation* operation, const WarpCaseSpec* spec, const WarpImageView* source, WarpOutputView* output, WarpObservation* observation)
{
    if (operation == nullptr || spec == nullptr || source == nullptr || output == nullptr || observation == nullptr || !ValidBuffer(source->rgba, source->width, source->height, source->strideBytes, source->capacityBytes) || !ValidBuffer(output->rgba, output->width, output->height, output->strideBytes, output->capacityBytes) || source->validity == nullptr || source->validityCapacity < static_cast<size_t>(source->width) * source->height || output->coverage == nullptr || reinterpret_cast<uintptr_t>(output->coverage) % alignof(float) != 0 || output->coverageCapacity < static_cast<size_t>(output->width) * output->height || !ValidSpec(*spec) || spec->useConvenienceFunction > 1 || (spec->useConvenienceFunction && (spec->geometry != WarpIdentity || !std::isfinite(spec->convenienceMemoryArgument) || spec->convenienceMemoryArgument < 0.0)))
    {
        return WarpInvalidInput;
    }
    try
    {
        std::unique_lock<std::mutex> terminalLock(operation->terminalMutex);
        if (operation->running.exchange(true))
        {
            return WarpInvalidInput;
        }
        operation->terminalDecided = false;
        *observation = {};
        struct ExecutionScope
        {
            WarpValidationOperation& operation;
            WarpObservation& observation;
            ~ExecutionScope()
            {
                observation.isQuiescent = 1;
                operation.running.store(false);
            }
        } executionScope{*operation, *observation};
        terminalLock.unlock();
        const warp_validation::AllocationScope allocationScope(operation->probe);
        WarpValidationStatus result = StopStatus(*operation);
        {
            PendingPixels pending;
            if (result == WarpOk)
            {
                result = RunBackend(*operation, *spec, *source, *output, *observation, pending);
            }
            Checkpoint(*operation, WarpCleanupEntered);
            const std::lock_guard<std::mutex> commitLock(operation->terminalMutex);
            const auto stopped = StopStatus(*operation);
            result = stopped == WarpOk ? (operation->probe.WasDenied() && result != WarpOk ? WarpResourceExhausted : result) : stopped;
            operation->terminalDecided = true;
            if (result == WarpOk)
            {
                CommitPixels(pending, *output);
            }
        } // 待发像素先真实释放，再退它的独立租约；停止结果从未写入调用者输出。
        observation->numDeniedExternalAccesses = operation->numDenied;
        observation->numNativeAllocations = operation->probe.GetNumAllocations();
        observation->numNativeFrees = operation->probe.GetNumFrees();
        observation->peakBytes = std::max(observation->peakBytes, operation->probe.GetPeakBytes());
        observation->afterCleanupBytes = operation->ledger.GetUsedBytes();
        observation->retainedBytes = operation->ledger.GetUsedBytes();
        return result;
    }
    catch (const std::bad_alloc&)
    {
        return WarpResourceExhausted;
    }
    catch (...)
    {
        return WarpBackendFailure;
    }
}
extern "C" void WarpValidationRequestStop(WarpValidationOperation* operation, const WarpStopReason reason)
{
    if (operation != nullptr && (reason == WarpStopCanceled || reason == WarpStopDeadline))
    {
        try
        {
            const std::lock_guard<std::mutex> lock(operation->terminalMutex);
            if (!operation->running.load() || !operation->terminalDecided)
            {
                int expected = 0;
                operation->stop.compare_exchange_strong(expected, reason);
            }
        }
        catch (...)
        {
            int expected = 0;
            operation->stop.compare_exchange_strong(expected, reason);
        }
    }
}
extern "C" void WarpValidationDestroy(WarpValidationOperation* operation)
{
    delete operation;
}
