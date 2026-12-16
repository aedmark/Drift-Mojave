#include "ui/timeline/TimelineViewState.h"

#include <QVariant>
#include <algorithm>

TimelineViewState::TimelineViewState(QObject *parent)
    : QObject(parent)
{
}

int TimelineViewState::clipMoveTargetAtY(double y, const QVariantList &rowHeights, double gap) const
{
    if (y < 0.0)
        return -2;
    double top = 0.0;
    double previousHeight = 0.0;
    for (int i = 0; i < rowHeights.size(); ++i) {
        const double height = rowHeights.at(i).toDouble();
        if (height <= 0.0)
            continue;
        // Leave most of each row available for ordinary placement, even for very short rows.
        if (previousHeight > 0.0) {
            const double edge = std::min({8.0, previousHeight / 4.0, height / 4.0});
            if (y < top + edge)
                return -2 - i;
        }
        if (y < top + height - std::min(8.0, height / 4.0))
            return i;
        previousHeight = height;
        top += height + gap;
    }
    return -2 - int(rowHeights.size());
}

void TimelineViewState::setViewX(double x)
{
    if (qFuzzyCompare(m_viewX, x))
        return;
    m_viewX = x;
    emit viewChanged();
}

void TimelineViewState::setViewW(double w)
{
    if (qFuzzyCompare(m_viewW, w))
        return;
    m_viewW = w;
    emit viewChanged();
}

void TimelineViewState::setPxPerSecond(double pps)
{
    if (pps <= 0.0 || qFuzzyCompare(m_pxPerSecond, pps))
        return;
    m_pxPerSecond = pps;
    emit viewChanged();
}

void TimelineViewState::setTouchMode(bool touch)
{
    if (m_touchMode == touch)
        return;
    m_touchMode = touch;
    emit viewChanged();
}

void TimelineViewState::setGopOverlayVisible(bool visible)
{
    if (m_gopOverlayVisible == visible)
        return;
    m_gopOverlayVisible = visible;
    emit gopOverlayChanged();
}

void TimelineViewState::setStyle(const TimelineViewStyle &style)
{
    if (m_style == style)
        return;
    m_style = style;
    emit styleChanged();
}

void TimelineViewState::setTrimFollow(const QString &linkId, const QString &clipId,
                                      double start, double duration, double inPoint, double outPoint,
                                      const QStringList &rippleIds, double rippleDelta)
{
    m_trimFollowLinkId = linkId;
    m_trimFollowClipId = clipId;
    m_trimFollowStart = start;
    m_trimFollowDuration = duration;
    m_trimFollowIn = inPoint;
    m_trimFollowOut = outPoint;
    m_trimFollowActive = !linkId.isEmpty();
    setRippleShiftIds(rippleIds);
    m_rippleShiftDelta = rippleDelta;
    emit gestureChanged();
    emit trimFollowChanged();
}

void TimelineViewState::clearTrimFollow()
{
    if (!m_trimFollowActive)
        return;
    m_trimFollowActive = false;
    m_trimFollowLinkId.clear();
    m_trimFollowClipId.clear();
    setRippleShiftIds({});
    m_rippleShiftDelta = 0.0;
    emit gestureChanged();
    emit trimFollowChanged();
}

#include "moc_TimelineViewState.cpp"
