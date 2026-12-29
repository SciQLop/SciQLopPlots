#include "SciQLopPlots/Plotables/SampleSort.hpp"

#include <QDebug>
#include <QPointer>
#include <QPromise>
#include <QThreadPool>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <span>
#include <tuple>

namespace sqp
{
namespace
{

std::span<const double> keys_of(const SciQLopPyBuffer& x)
{
    return { static_cast<const double*>(x.raw_data()), x.flat_size() };
}

std::vector<std::size_t> drawing_order(std::span<const double> keys)
{
    // The key next to its index, not looked up through it: twice as fast on millions of samples.
    std::vector<std::pair<double, std::size_t>> pairs;
    pairs.reserve(keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i)
        if (!std::isnan(keys[i]))
            pairs.emplace_back(keys[i], i);
    std::ranges::sort(pairs);
    std::vector<std::size_t> order(pairs.size());
    std::ranges::transform(pairs, order.begin(), [](const auto& pair) { return pair.second; });
    return order;
}

//! The rows of \a buffer (one per sample) in this order, stored row after row.
SciQLopPyBuffer rows_in_order(const SciQLopPyBuffer& buffer, const std::vector<std::size_t>& order)
{
    const std::size_t rows = buffer.size(0);
    const std::size_t columns = buffer.ndim() == 1 ? 1 : buffer.size(1);
    const std::size_t item = buffer.item_size();
    const bool row_major = buffer.ndim() == 1 || buffer.row_major();
    const auto* from = static_cast<const unsigned char*>(buffer.raw_data());
    std::vector<unsigned char> bytes(order.size() * columns * item);
    auto* to = bytes.data();
    for (const std::size_t row : order)
        for (std::size_t column = 0; column < columns; ++column, to += item)
            std::memcpy(to, from + (row_major ? row * columns + column : column * rows + row) * item,
                        item);
    auto shape = buffer.shape();
    shape[0] = order.size();
    return { std::move(bytes), buffer.format_code(), item, std::move(shape) };
}

SciQLopPyBuffer doubles(const std::vector<double>& values, std::vector<std::size_t> shape)
{
    std::vector<unsigned char> bytes(values.size() * sizeof(double));
    std::memcpy(bytes.data(), values.data(), bytes.size());
    return { std::move(bytes), 'd', sizeof(double), std::move(shape) };
}

}

KeyOrder key_order(const SciQLopPyBuffer& x)
{
    KeyOrder found;
    double lowest = std::numeric_limits<double>::infinity(), highest = -lowest;
    double previous = -std::numeric_limits<double>::infinity();
    for (const double key : keys_of(x))
    {
        found.increasing &= previous <= key; // false for a NaN on either side
        previous = key;
        found.count += !std::isnan(key);
        lowest = key < lowest ? key : lowest;
        highest = key > highest ? key : highest;
    }
    if (found.count > 0)
        std::tie(found.first, found.last) = std::pair { lowest, highest };
    return found;
}

SampleBatch by_increasing_x(const SampleBatch& batch)
{
    const auto order = drawing_order(keys_of(batch.x));
    ColorValues colors;
    if (batch.colors && batch.colors->size() == batch.x.flat_size())
    {
        std::vector<double> values(order.size());
        std::ranges::transform(order, values.begin(),
                               [&given = *batch.colors](std::size_t i) { return given[i]; });
        colors = std::make_shared<const std::vector<double>>(std::move(values));
    }
    return { rows_in_order(batch.x, order), rows_in_order(batch.y, order), std::move(colors) };
}

SampleBatch without_values(const KeyOrder& keys, std::size_t columns)
{
    const std::vector<double> nothing(2 * columns, std::numeric_limits<double>::quiet_NaN());
    return { doubles({ keys.first, keys.last }, { 2 }), doubles(nothing, { 2, columns }), nullptr };
}

BackgroundSort::BackgroundSort(std::function<void(SampleBatch)> deliver)
        : m_deliver(std::move(deliver))
{
    QObject::connect(&m_watcher, &QFutureWatcherBase::finished, &m_watcher, [this] { finished(); });
}

void BackgroundSort::submit(SampleBatch batch)
{
    if (m_running)
        m_waiting = std::move(batch);
    else
        start(std::move(batch));
}

void BackgroundSort::start(SampleBatch batch)
{
    m_running = true;
    auto promise = std::make_shared<QPromise<SampleBatch>>();
    promise->start();
    m_watcher.setFuture(promise->future());
    QThreadPool::globalInstance()->start(
        [promise, batch = std::move(batch)]
        {
            try
            {
                promise->addResult(by_increasing_x(batch));
            }
            catch (const std::exception& e)
            {
                qWarning() << "SciQLopPlots: could not sort the samples of a graph by x:" << e.what();
            }
            promise->finish();
        });
}

void BackgroundSort::cancel()
{
    m_waiting.reset();
    m_running = false;
    m_watcher.setFuture({});
}

void BackgroundSort::finished()
{
    if (!m_running)
        return; // the empty future cancel() watches
    const auto future = m_watcher.future();
    m_running = false;
    if (m_waiting)
        start(*std::exchange(m_waiting, std::nullopt));
    // Out of memory: an empty batch still ends the wait.
    auto batch = future.resultCount() > 0 ? future.result() : SampleBatch {};
    const auto deliver = m_deliver; // it may delete this object
    deliver(std::move(batch));
}

void BackgroundSort::finish()
{
    const QPointer<QObject> alive(&m_watcher);
    while (alive && m_running)
    {
        auto future = m_watcher.future();
        future.waitForFinished();
        finished();
    }
}

}
