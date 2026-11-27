#include "opt/ir/plan_loader.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

#include "opt/ir/plan_builder.hpp"

namespace opt {

namespace {

std::string ToUpper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

ColumnId ResolveColumn(const std::string& name, const Catalog& catalog) {
    const ColumnDef* col = catalog.FindColumnByQualifiedName(name);
    if (!col) {
        throw std::runtime_error("Unknown column in query JSON: " + name);
    }
    return col->id;
}

ScalarExprPtr ParseScalarExpr(const nlohmann::json& j, const Catalog& catalog) {
    if (j.is_null()) return nullptr;
    if (!j.is_object()) {
        throw std::runtime_error("Scalar expression must be a JSON object");
    }
    if (j.contains("col") && j["col"].is_string()) {
        return ScalarExpr::MakeCol(ResolveColumn(j["col"].get<std::string>(), catalog));
    }
    if (j.contains("literal")) {
        const auto& lit = j["literal"];
        if (lit.is_boolean()) return ScalarExpr::MakeBool(lit.get<bool>());
        if (lit.is_number_integer()) return ScalarExpr::MakeInt(lit.get<int64_t>());
        if (lit.is_number_float()) return ScalarExpr::MakeFloat(lit.get<double>());
        if (lit.is_string()) return ScalarExpr::MakeString(lit.get<std::string>());
        throw std::runtime_error("Unsupported literal type in query JSON");
    }
    if (!j.contains("op") || !j["op"].is_string()) {
        throw std::runtime_error("Scalar expression missing 'op', 'col', or 'literal'");
    }

    std::string op = ToUpper(j["op"].get<std::string>());
    if (op == "IS_NULL" || op == "IS_NOT_NULL") {
        return ScalarExpr::MakeIsNull(ParseScalarExpr(j.at("child"), catalog),
                                      op == "IS_NOT_NULL");
    }

    ScalarExprPtr lhs = ParseScalarExpr(j.at("left"), catalog);
    ScalarExprPtr rhs = ParseScalarExpr(j.at("right"), catalog);

    if (op == "=" || op == "EQ") return ScalarExpr::MakeComp(CompOp::kEq, lhs, rhs);
    if (op == "!=" || op == "NE") return ScalarExpr::MakeComp(CompOp::kNe, lhs, rhs);
    if (op == "<" || op == "LT") return ScalarExpr::MakeComp(CompOp::kLt, lhs, rhs);
    if (op == "<=" || op == "LE") return ScalarExpr::MakeComp(CompOp::kLe, lhs, rhs);
    if (op == ">" || op == "Gt" || op == "GT") return ScalarExpr::MakeComp(CompOp::kGt, lhs, rhs);
    if (op == ">=" || op == "GE") return ScalarExpr::MakeComp(CompOp::kGe, lhs, rhs);
    if (op == "AND") return ScalarExpr::MakeAnd(lhs, rhs);
    if (op == "OR") return ScalarExpr::MakeOr(lhs, rhs);
    if (op == "+") return ScalarExpr::MakeArith(ArithOp::kAdd, lhs, rhs);
    if (op == "-") return ScalarExpr::MakeArith(ArithOp::kSub, lhs, rhs);
    if (op == "*") return ScalarExpr::MakeArith(ArithOp::kMul, lhs, rhs);
    if (op == "/") return ScalarExpr::MakeArith(ArithOp::kDiv, lhs, rhs);

    throw std::runtime_error("Unsupported scalar operator in query JSON: " + op);
}

AggFuncType ParseAggFunc(const std::string& s) {
    std::string u = ToUpper(s);
    if (u == "COUNT") return AggFuncType::kCount;
    if (u == "SUM") return AggFuncType::kSum;
    if (u == "MIN") return AggFuncType::kMin;
    if (u == "MAX") return AggFuncType::kMax;
    if (u == "AVG") return AggFuncType::kAvg;
    throw std::runtime_error("Unsupported aggregate function: " + s);
}

LogicalPlanNodePtr ParsePlanNode(const nlohmann::json& j, const PlanBuilder& pb,
                                 const Catalog& catalog) {
    if (!j.is_object() || !j.contains("op") || !j["op"].is_string()) {
        throw std::runtime_error("Plan node must be a JSON object with string 'op'");
    }
    std::string op = ToUpper(j["op"].get<std::string>());
    if (op == "SCAN") {
        return pb.Scan(j.at("table").get<std::string>());
    }
    if (op == "FILTER") {
        return pb.Filter(ParsePlanNode(j.at("input"), pb, catalog),
                         ParseScalarExpr(j.at("predicate"), catalog));
    }
    if (op == "PROJECT") {
        std::vector<ColumnId> cols;
        for (const auto& c : j.at("columns")) {
            cols.push_back(ResolveColumn(c.get<std::string>(), catalog));
        }
        return pb.Project(ParsePlanNode(j.at("input"), pb, catalog), std::move(cols));
    }
    if (op == "JOIN") {
        JoinType jt = JoinType::kInner;
        if (j.contains("join_type") && ToUpper(j["join_type"].get<std::string>()) == "LEFT") {
            jt = JoinType::kLeft;
        }
        ScalarExprPtr cond = j.contains("condition") && !j["condition"].is_null()
                                 ? ParseScalarExpr(j["condition"], catalog)
                                 : nullptr;
        return pb.Join(ParsePlanNode(j.at("left"), pb, catalog),
                       ParsePlanNode(j.at("right"), pb, catalog), std::move(cond), jt);
    }
    if (op == "AGGREGATE") {
        std::vector<ColumnId> gb;
        if (j.contains("group_by")) {
            for (const auto& c : j["group_by"]) {
                gb.push_back(ResolveColumn(c.get<std::string>(), catalog));
            }
        }
        std::vector<AggExpr> aggs;
        if (j.contains("aggs")) {
            for (const auto& a : j["aggs"]) {
                aggs.push_back(AggExpr{
                    .func = ParseAggFunc(a.at("func").get<std::string>()),
                    .input_col = ResolveColumn(a.at("input").get<std::string>(), catalog),
                    .output_col = ResolveColumn(a.at("output").get<std::string>(), catalog),
                });
            }
        }
        return pb.Aggregate(ParsePlanNode(j.at("input"), pb, catalog), std::move(gb),
                            std::move(aggs));
    }
    throw std::runtime_error("Unsupported plan operator in query JSON: " + op);
}

}  // namespace

LoadedQuery PlanLoader::LoadFromJsonString(const std::string& json_str, const Catalog& catalog) {
    nlohmann::json root;
    try {
        root = nlohmann::json::parse(json_str);
    } catch (const nlohmann::json::parse_error& e) {
        throw std::runtime_error(std::string("Failed to parse query JSON: ") + e.what());
    }

    PlanBuilder pb(catalog);
    PropertySet req_props = PropertySet::Empty();

    if (root.contains("order_by") && root["order_by"].is_array()) {
        for (const auto& item : root["order_by"]) {
            ColumnId cid = ResolveColumn(item.at("column").get<std::string>(), catalog);
            SortDirection dir = SortDirection::kAsc;
            if (item.contains("direction") &&
                ToUpper(item["direction"].get<std::string>()) == "DESC") {
                dir = SortDirection::kDesc;
            }
            req_props.sort_order.push_back(SortSpec{cid, dir});
        }
    }

    const nlohmann::json& plan_json = root.contains("plan") ? root["plan"] : root;
    return LoadedQuery{
        .plan = ParsePlanNode(plan_json, pb, catalog),
        .required_props = std::move(req_props),
    };
}

LoadedQuery PlanLoader::LoadFromFile(const std::filesystem::path& file_path,
                                     const Catalog& catalog) {
    std::ifstream in(file_path);
    if (!in.is_open()) {
        throw std::runtime_error("Cannot open query file: " + file_path.string());
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return LoadFromJsonString(ss.str(), catalog);
}

}  // namespace opt
