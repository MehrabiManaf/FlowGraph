// SPDX-License-Identifier: GPL-3.0-only
#include "ControlSupport.hpp"
#include <FlowGraph/SharedTypes/Geometry.hpp>
#include <GLWidgets/Charts/Gauge.hpp>
#include <GLWidgets/Charts/HeatMap.hpp>
#include <GLWidgets/Charts/HistogramChart.hpp>
#include <GLWidgets/Charts/ScatterChart.hpp>
#include <GLWidgets/Charts/Sparkline.hpp>
#include <charconv>
#include <cmath>

namespace flowgui::controls {
std::vector<ControlType::Property> chartProperties(std::initializer_list<ControlType::Property> extra) {
    std::vector<ControlType::Property> properties{
        {"titleLocation", "Title location", 0, {"Top", "Bottom"}},
        {"titleAlignment", "Title alignment", 0, {"Start", "Center", "End"}},
        {"legend", "Show Legend", true},
        {"legendLocation", "Legend location", 0, {"Top", "Bottom", "Start side", "End side"}},
        {"legendAlignment", "Legend alignment", 0, {"Start", "Center", "End"}}
    };
    properties.insert(properties.end(), extra.begin(), extra.end());
    return properties;
}

void configureChart(glw::Chart& chart, const ControlSettings& props) {
    constexpr glw::Alignment alignments[]{glw::Alignment::Start, glw::Alignment::Center, glw::Alignment::End};
    const auto alignment = [&](const char* key) {
        return alignments[std::clamp<std::int64_t>(props[key].asInt(), 0, 2)];
    };
    chart.setStretch(1);
    chart.setMinimumSize({150, 100});
    chart.setTitlePlacement(static_cast<glw::Chart::TitleLocation>(std::clamp<std::int64_t>(props["titleLocation"].asInt(), 0, 1)),
                            alignment("titleAlignment"));
    chart.setLegendPlacement(static_cast<glw::Chart::LegendLocation>(std::clamp<std::int64_t>(props["legendLocation"].asInt(), 0, 3)),
                             alignment("legendAlignment"));
    chart.setLegendVisible(props["legend"].asBool());
}

namespace {
using Int = std::int64_t;
using Numbers = std::vector<double>;
using Property = ControlType::Property;

std::size_t capacity(const fg::Json& field) {
    return static_cast<std::size_t>(std::clamp<Int>(field.asInt(), 0, 1000000));
}

Numbers numbers(const fg::Json& data) {
    Numbers result;
    for (const auto& entry : data.items()) result.push_back(entry.asFloat());
    return result;
}

template<class View, class Create, class Methods>
ControlType dashboard(const char* type, const char* target, const char* label, std::vector<Property> props, Create create,
                      Methods methods, bool title = true, bool legend = false) {
    if (title) {
        auto decoration = chartProperties({});
        if (!legend) decoration.resize(2);
        props.insert(props.begin(), decoration.begin(), decoration.end());
    }
    return {.type = type,
        .create = [create, title](const FormItem& item, FormEvent fire) {
            const ControlSettings settings(item);
            auto view = create(settings, fire);
            if (title) {
                view->setTitle(glw::LocalizedText(item.title));
                configureChart(*view, settings);
            }
            return view;
        },
        .operations = [methods, target, title, legend, label](fg::Registry& reg, const std::string& id, glw::Widget* widget, const UiDispatch& dispatch) {
            if (!id.empty()) return;
            const auto category = std::string("Charts|") + label;
            Commands<View> cmd{reg, id, widget, dispatch, target, category.c_str()};
            if (legend) registerChartCommands(cmd);
            else if (title) cmd.add("Set Title", {"Title"}, +[](View& chart, std::string text) { chart.setTitle(glw::LocalizedText(text)); });
            methods(cmd);
        },
        .properties = std::move(props),
        .setTitle = [](glw::Widget& widget, const std::string& title) { static_cast<View&>(widget).setTitle(glw::LocalizedText(title)); },
        .targetType = target, .targetLabel = label, .target = makeTarget<TypedControlReference<View>>};
}

template<class Base>
class SeriesChart final : public Base {
public:
    using Base::Base;
    auto& ensure(std::string key, const fg::Json& row = {}) {
        if (key.empty()) key = keys.empty() ? "Series1" : keys.front();
        const auto found = std::ranges::find(keys, key);
        if (found != keys.end()) return *this->series()[std::size_t(found - keys.begin())];
        keys.push_back(key);
        const auto name = glw::LocalizedText(row["label"].asString(key));
        const auto color = parseColor(row["color"].asString());
        const auto limit = capacity(row["capacity"]);
        if constexpr (std::is_same_v<Base, glw::ScatterChart>)
            return this->addSeries({.name = name, .color = color, .capacity = limit, .trend = row["trend"].asBool()});
        else return this->addSeries({.name = name, .color = color, .capacity = limit});
    }
    auto& get(const std::string& key) const {
        const auto found = key.empty() ? keys.begin() : std::ranges::find(keys, key);
        if (found == keys.end()) throw fg::ScriptError("Unknown series: " + key);
        return *this->series()[std::size_t(found - keys.begin())];
    }
    std::vector<std::string> keys;
};

template<class View>
void seriesCommands(Commands<View>& cmd) {
    cmd.read("Get Series Keys", {}, +[](const View& view) { return view.keys; });
    cmd.read("Get Series Count", {}, +[](const View& view) { return Int(view.keys.size()); });
    cmd.read("Get Value Count", {"Series"}, +[](const View& view, std::string key) { return Int(view.get(key).size()); });
    cmd.change("Clear Series", {"Series"}, +[](View& view, std::string key) { view.get(key).clear(); }, "Clear one series by key.");
    cmd.add("Clear", {}, +[](View& view) { for (const auto& series : view.series()) series->clear(); });
}
} // namespace

ControlType gaugeType() {
    using G = glw::Gauge;
    return dashboard<G>("Gauge", "FormGauge", "Gauge",
        {{"value", "Initial value", 50.0, {}, -1e12, 1e12}, {"minimum", "Minimum", 0.0, {}, -1e12, 1e12},
         {"maximum", "Maximum", 100.0, {}, -1e12, 1e12}, {"unit", "Unit", ""}, {"needle", "Needle", false},
         {"sweep", "Sweep (degrees)", 270, {}, 10, 360, true},
         {"autoStart", "Automatic start angle", true, {}, 0, 0, true}, {"startAngle", "Start angle (°)", 135.0, {}, -360, 360, true, 1},
         {"thickness", "Thickness (%)", 20, {}, 2, 65, true}, {"ends", "Show limits", true, {}, 0, 0, true}},
        [](const ControlSettings& s, const FormEvent&) {
            const auto low = s["minimum"].asFloat(), high = s["maximum"].asFloat();
            auto gauge = std::make_unique<G>(G::Props{.range = {std::min(low, high), low == high ? low + 1 : std::max(low, high)},
                .sweep = float(s["sweep"].asInt()), .thickness = float(s["thickness"].asInt()) / 100,
                .unit = s["unit"].asString(), .needle = s["needle"].asBool(), .ends = s["ends"].asBool(),
                .startAngle = s["autoStart"].asBool() ? std::nullopt : std::optional{float(s["startAngle"].asFloat())}});
            gauge->setValue(s["value"].asFloat());
            return gauge;
        }, [](Commands<G>& cmd) {
            cmd.methods->method("Set Value", [](TypedControlReference<G>& target, double value) { target.setGauge<G>(value); }, {"Value"});
            cmd.add("Set Unit", {"Unit"}, +[](G& gauge, std::string unit) { gauge.setUnit(std::move(unit)); });
            cmd.change("Set Range", {"Minimum", "Maximum"}, +[](G& gauge, double low, double high) {
                if (!(low < high)) throw fg::ScriptError("Maximum must be greater than minimum.");
                gauge.setRange({low, high});
            }, "Changes the displayed limits.");
            cmd.read("Get Value", {}, +[](const G& gauge) { return gauge.value(); });
            cmd.read("Get Minimum", {}, +[](const G& gauge) { return gauge.range().low; });
            cmd.read("Get Maximum", {}, +[](const G& gauge) { return gauge.range().high; });
        });
}

ControlType sparklineType() {
    using S = glw::Sparkline;
    return dashboard<S>("Sparkline", "FormSparkline", "Sparkline",
        {{"values", "Initial values", fg::Json::array()}, {"capacity", "Point limit", 60, {}, 0, 1000000},
         {"kind", "Drawing mode", 0, {"Line", "Columns"}}, {"area", "Area", true}, {"extremes", "Mark extremes", false}},
        [](const ControlSettings& s, const FormEvent&) {
            auto view = std::make_unique<S>(S::Props{.kind = s["kind"].asInt() ? S::Kind::Columns : S::Kind::Line,
                .capacity = capacity(s["capacity"]), .area = s["area"].asBool(), .extremes = s["extremes"].asBool()});
            view->setValues(numbers(s["values"]));
            view->setMinimumSize({64, 36});
            view->setAlignment(glw::Alignment::Stretch, glw::Alignment::Center);
            return view;
        }, [](Commands<S>& cmd) {
            cmd.add("Append Value", {"Value"}, +[](S& view, double value) { view.append(value); });
            cmd.add("Set Values", {"Values"}, +[](S& view, Numbers values) { view.setValues(values); });
            cmd.add("Set Level", {"Value"}, +[](S& view, double level) { view.setLevel(level); });
            cmd.add("Clear Level", {}, +[](S& view) { view.setLevel({}); });
            cmd.add("Clear", {}, +[](S& view) { view.clear(); });
            cmd.read("Get Value Count", {}, +[](const S& view) { return Int(view.data().size()); });
            cmd.read("Get Last Value", {}, +[](const S& view) { return view.data().size() ? view.last() : 0.0; });
        }, false);
}

ControlType scatterType() {
    using S = SeriesChart<glw::ScatterChart>;
    return dashboard<S>("ScatterChart", "FormScatterChart", "Scatter Chart",
        {{"logX", "Logarithmic X", false}, {"logY", "Logarithmic Y", false}},
        [](const ControlSettings& s, const FormEvent&) {
            auto view = std::make_unique<S>(S::Props{.logX = s["logX"].asBool(), .logY = s["logY"].asBool()});
            for (const auto& row : s["series"].items()) {
                auto& series = view->ensure(row["id"].asString(), row);
                double x = 0;
                for (const auto& y : row["values"].items()) series.append(x++, y.asFloat());
            }
            return view;
        }, [](Commands<S>& cmd) {
            seriesCommands(cmd);
            cmd.add("Append Point", {"Series", "Point"}, +[](S& view, std::string key, fg::Point2D point) { view.ensure(key).append(point.x, point.y); });
            cmd.add("Append Bubble", {"Series", "Point", "Size"}, +[](S& view, std::string key, fg::Point2D point, double size) {
                view.ensure(key).append(point.x, point.y, size);
            });
            using Data = std::pair<std::string, std::vector<glw::ChartPoint>>;
            const auto convert = +[](std::string key, std::vector<fg::Point2D> points) {
                Data data{std::move(key), {}};
                data.second.reserve(points.size());
                for (const auto& p : points) data.second.push_back({p.x, p.y});
                return data;
            };
            cmd.validated("Set Points", {"Series", "Points"}, convert, +[](S& view, Data data) {
                auto& series = view.ensure(data.first);
                series.clear();
                series.append(data.second);
            });
            cmd.validated("Append Points", {"Series", "Points"}, convert, +[](S& view, Data data) {
                view.ensure(data.first).append(data.second);
            });
            cmd.read("Get Point", {"Series", "Index"}, +[](const S& view, std::string key, Int index) {
                const auto& series = view.get(key);
                if (index < 0 || std::size_t(index) >= series.size()) throw fg::ScriptError("Point index is out of range.");
                return fg::Point2D{series.x(std::size_t(index)), series.y(std::size_t(index))};
            });
            cmd.add("Reset View", {}, +[](S& view) { view.resetView(); });
        }, true, true);
}

ControlType histogramType() {
    using H = SeriesChart<glw::HistogramChart>;
    return dashboard<H>("Histogram", "FormHistogram", "Histogram",
        {{"bins", "Bins (0 = automatic)", 0, {}, 0, 1000}, {"percent", "Show percentages", false},
         {"mean", "Show mean", false}, {"cumulative", "Cumulative", false}},
        [](const ControlSettings& s, const FormEvent&) {
            auto view = std::make_unique<H>(H::Props{.bins = int(std::clamp<Int>(s["bins"].asInt(), 0, 1000)),
                .scale = s["percent"].asBool() ? H::Scale::Percent : H::Scale::Count,
                .mean = s["mean"].asBool(), .cumulative = s["cumulative"].asBool()});
            for (const auto& row : s["series"].items()) view->ensure(row["id"].asString(), row).add(numbers(row["values"]));
            return view;
        }, [](Commands<H>& cmd) {
            seriesCommands(cmd);
            cmd.add("Append Value", {"Series", "Value"}, +[](H& view, std::string key, double value) { view.ensure(key).add(value); });
            cmd.add("Append Values", {"Series", "Values"}, +[](H& view, std::string key, Numbers values) { view.ensure(key).add(values); });
            cmd.add("Set Values", {"Series", "Values"}, +[](H& view, std::string key, Numbers values) {
                auto& series = view.ensure(key);
                series.clear();
                series.add(values);
            });
            cmd.add("Set Bins", {"Count"}, +[](H& view, Int bins) { view.setBins(int(std::clamp<Int>(bins, 0, 1000))); });
            cmd.read("Get Mean", {"Series"}, +[](const H& view, std::string key) { return view.get(key).mean(); });
            cmd.read("Get Quantile", {"Series", "Fraction"}, +[](const H& view, std::string key, double q) {
                return view.get(key).quantile(std::clamp(q, 0.0, 1.0));
            });
        }, true, true);
}

ControlType heatMapType() {
    using H = glw::HeatMap;
    auto type = dashboard<H>("HeatMap", "FormHeatMap", "Heat Map",
        {{"categories", "Row names", fg::Json::array()}, {"capacity", "History capacity", 0, {}, 0, 1000000},
         {"showValues", "Show values", true}, {"values", "Initial values", fg::Json::array()}},
        [](const ControlSettings& s, const FormEvent& fire) {
            H::Props props{.capacity = capacity(s["capacity"]), .values = s["showValues"].asBool()};
            for (const auto& row : s["categories"].items()) props.rows.emplace_back(row.asString());
            auto view = std::make_unique<H>(std::move(props));
            const auto values = numbers(s["values"]);
            const auto rows = view->rowCount() ? view->rowCount() : values.size();
            for (size_t i = 0; i < values.size(); i += rows)
                view->appendColumn(std::span(values).subspan(i, std::min(values.size() - i, rows)));
            if (fire) view->setOnCellClicked([fire, map = view.get()](std::size_t column, std::size_t row) {
                emit(fire, "Cell Clicked", {Int(column), Int(row), map->value(column, row)});
            });
            return view;
        }, [](Commands<H>& cmd) {
            cmd.add("Append Column", {"Values"}, +[](H& view, Numbers values) { view.appendColumn(values); });
            cmd.add("Set Rows", {"Names"}, +[](H& view, std::vector<std::string> names) {
                std::vector<glw::LocalizedText> rows;
                for (auto& name : names) rows.emplace_back(std::move(name));
                view.setRows(std::move(rows));
            });
            cmd.change("Set Cell", {"Column", "Row", "Value"}, +[](H& view, Int column, Int row, double value) {
                if (column < 0 || std::size_t(column) < view.firstColumn() || std::size_t(column) >= view.firstColumn() + view.columnCount() ||
                    row < 0 || std::size_t(row) >= view.rowCount()) throw fg::ScriptError("Cell index is out of range.");
                view.setValue(std::size_t(column), std::size_t(row), value);
            }, "Changes one cell of an existing column.");
            cmd.read("Get Cell", {"Column", "Row"}, +[](const H& view, Int column, Int row) {
                return view.value(std::size_t(column), std::size_t(row));
            });
            cmd.read("Get First Column", {}, +[](const H& view) { return Int(view.firstColumn()); });
            cmd.read("Get Column Count", {}, +[](const H& view) { return Int(view.columnCount()); });
            cmd.read("Get Row Count", {}, +[](const H& view) { return Int(view.rowCount()); });
            cmd.add("Clear", {}, +[](H& view) { view.clear(); });
            cmd.add("Reset View", {}, +[](H& view) { view.resetView(); });
        });
    type.events = {{"Cell Clicked", {{"Column", "int"}, {"Row", "int"}, {"Value", "float"}}}};
    return type;
}

} // namespace flowgui::controls
