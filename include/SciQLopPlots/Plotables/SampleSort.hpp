#pragma once
#include "SciQLopPlots/Python/PythonInterface.hpp"

#include <QFutureWatcher>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace sqp
{

using ColorValues = std::shared_ptr<const std::vector<double>>;

//! Samples ready to draw: by increasing x, each with its colour when there is one per sample.
struct SampleBatch
{
    SciQLopPyBuffer x, y;
    ColorValues colors;
};

struct KeyOrder
{
    bool increasing = true;
    double first = 0., last = 0.; //!< the smallest and largest x that are not NaN
    std::size_t count = 0;        //!< how many are not NaN
};

KeyOrder key_order(const SciQLopPyBuffer& x);

//! A sorted copy, without the samples whose x is NaN.
SampleBatch by_increasing_x(const SampleBatch& batch);

//! Two samples without values, at both ends of x: they give a graph its columns and its x range
//! while its first batch is being sorted.
SampleBatch without_values(const KeyOrder& keys, std::size_t columns);

/*!
 * Sorts batches on a worker thread, one at a time, and delivers each on the caller's thread.
 * A batch submitted meanwhile waits, and replaces the one that waited already.
 */
class BackgroundSort
{
    QFutureWatcher<SampleBatch> m_watcher;
    std::optional<SampleBatch> m_waiting;
    std::function<void(SampleBatch)> m_deliver;
    bool m_running = false;

    void start(SampleBatch batch);
    void finished();

public:
    //! \a deliver may delete this object.
    explicit BackgroundSort(std::function<void(SampleBatch)> deliver);

    void submit(SampleBatch batch);
    void cancel();
    //! Blocks until everything submitted is delivered.
    void finish();
    bool running() const noexcept { return m_running; }
};

//! What a graph's QCustomPlot plottable tells while its samples are being sorted: data are pending.
//! NeoQCP then shows it busy, and the plot's first fit waits.
class SortPending
{
public:
    virtual ~SortPending() = default;
    virtual void set_sort_pending(bool pending) = 0;
};

template <typename MultiGraph>
class WithSortPending final : public MultiGraph, public SortPending
{
    bool m_sort_pending = false;

public:
    using MultiGraph::MultiGraph;

    bool hasPendingData() const override { return m_sort_pending || MultiGraph::hasPendingData(); }

    void set_sort_pending(bool pending) override
    {
        m_sort_pending = pending;
        this->updateEffectiveBusy();
    }
};

}
