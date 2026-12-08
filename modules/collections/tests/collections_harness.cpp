// Runs operation scripts from check_collections.py on pyish's collections and prints, for each
// operation, its result and the container's repr (or the exception), for comparison with
// CPython running the same script.
//
// A script is lines of space-separated tokens. "new deque|counter|ordereddict|defaultdict
// [maxlen]" starts a container; other lines are "<op> <args...>". A value is "i:<int>" or
// "s:<text>"; a list is values joined by commas ("-" for an empty one); a mapping is
// key=value pairs joined by commas.
#include <pyish/collections.h>

#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace pyish;
using namespace pyish::collections;

namespace {

AnyObject value(const std::string& token) {
    if (token.rfind("i:", 0) == 0) return AnyObject(Int(std::stoll(token.substr(2))));
    if (token.rfind("s:", 0) == 0) return AnyObject(str(token.substr(2)));
    throw std::runtime_error("bad value " + token);
}

std::vector<std::string> split(const std::string& text, char sep) {
    std::vector<std::string> parts;
    if (text == "-") return parts;
    std::string part;
    std::istringstream in(text);
    while (std::getline(in, part, sep)) parts.push_back(part);
    return parts;
}

List list_of(const std::string& text) {
    List items;
    for (const auto& t : split(text, ',')) items.append(value(t));
    return items;
}

Counter counter_of(const std::string& text) {
    Counter c;
    for (const auto& pair : split(text, ',')) {
        const auto eq = pair.find('=');
        c.set(ObjectKey(value(pair.substr(0, eq))), value(pair.substr(eq + 1)).as<Int>());
    }
    return c;
}

OrderedDict ordered_of(const std::string& text) {
    OrderedDict d;
    for (const auto& pair : split(text, ',')) {
        const auto eq = pair.find('=');
        d.set(ObjectKey(value(pair.substr(0, eq))), value(pair.substr(eq + 1)));
    }
    return d;
}

long long num(const std::string& token) { return std::stoll(token); }

std::string run_deque(deque& d, const std::vector<std::string>& a) {
    const std::string& op = a[0];
    if (op == "append") { d.append(value(a[1])); return "None"; }
    if (op == "appendleft") { d.appendleft(value(a[1])); return "None"; }
    if (op == "pop") return d.pop().repr().utf8();
    if (op == "popleft") return d.popleft().repr().utf8();
    if (op == "extend") { d.extend(list_of(a[1])); return "None"; }
    if (op == "extendleft") { d.extendleft(list_of(a[1])); return "None"; }
    if (op == "rotate") { d.rotate(num(a[1])); return "None"; }
    if (op == "insert") { d.insert(num(a[1]), value(a[2])); return "None"; }
    if (op == "remove") { d.remove(value(a[1])); return "None"; }
    if (op == "index") return std::to_string(d.index(value(a[1]), num(a[2]), num(a[3])));
    if (op == "count") return std::to_string(d.count(value(a[1])));
    if (op == "getitem") return d[num(a[1])].repr().utf8();
    if (op == "setitem") { d[num(a[1])] = value(a[2]); return "None"; }
    if (op == "delitem") { d.__delitem__(Int(num(a[1]))); return "None"; }
    if (op == "reverse") { d.reverse(); return "None"; }
    if (op == "clear") { d.clear(); return "None"; }
    if (op == "contains") return d.contains(value(a[1])) ? "True" : "False";
    if (op == "len") return std::to_string(d.size());
    if (op == "lt") return d < deque(list_of(a[1])) ? "True" : "False";
    if (op == "eq") return d == deque(list_of(a[1])) ? "True" : "False";
    if (op == "add") return (d + deque(list_of(a[1]))).repr().utf8();
    throw std::runtime_error("bad deque op " + op);
}

std::string run_counter(Counter& c, const std::vector<std::string>& a) {
    const std::string& op = a[0];
    if (op == "inc") { c[ObjectKey(value(a[1]))] += value(a[2]).as<Int>(); return "None"; }
    if (op == "dec") { c[ObjectKey(value(a[1]))] -= value(a[2]).as<Int>(); return "None"; }
    if (op == "set") { c[ObjectKey(value(a[1]))] = value(a[2]).as<Int>(); return "None"; }
    if (op == "get") return c[ObjectKey(value(a[1]))].repr().utf8();
    if (op == "update") { c.update(list_of(a[1])); return "None"; }
    if (op == "subtract") { c.subtract(list_of(a[1])); return "None"; }
    if (op == "update_counter") { c.update(counter_of(a[1])); return "None"; }
    if (op == "subtract_counter") { c.subtract(counter_of(a[1])); return "None"; }
    if (op == "pop") return c.pop(ObjectKey(value(a[1]))).repr().utf8();
    if (op == "popitem") return c.popitem().repr().utf8();
    if (op == "most_common") return c.most_common(static_cast<std::size_t>(num(a[1]))).repr().utf8();
    if (op == "elements") return c.elements().repr().utf8();
    if (op == "total") return c.total().repr().utf8();
    if (op == "add") return (c + counter_of(a[1])).repr().utf8();
    if (op == "sub") return (c - counter_of(a[1])).repr().utf8();
    if (op == "and") return (c & counter_of(a[1])).repr().utf8();
    if (op == "or") return (c | counter_of(a[1])).repr().utf8();
    if (op == "iadd") { c += counter_of(a[1]); return "None"; }
    if (op == "isub") { c -= counter_of(a[1]); return "None"; }
    if (op == "iand") { c &= counter_of(a[1]); return "None"; }
    if (op == "ior") { c |= counter_of(a[1]); return "None"; }
    if (op == "pos") return (+c).repr().utf8();
    if (op == "neg") return (-c).repr().utf8();
    if (op == "eq") return c == counter_of(a[1]) ? "True" : "False";
    if (op == "le") return c <= counter_of(a[1]) ? "True" : "False";
    if (op == "lt") return c < counter_of(a[1]) ? "True" : "False";
    if (op == "len") return std::to_string(c.size());
    throw std::runtime_error("bad counter op " + op);
}

std::string run_ordered(OrderedDict& d, const std::vector<std::string>& a) {
    const std::string& op = a[0];
    if (op == "set") { d.set(ObjectKey(value(a[1])), value(a[2])); return "None"; }
    if (op == "get") return d.at(ObjectKey(value(a[1]))).repr().utf8();
    if (op == "pop") return d.pop(ObjectKey(value(a[1]))).repr().utf8();
    if (op == "popitem") return d.popitem(a[1] == "1").repr().utf8();
    if (op == "move_to_end") { d.move_to_end(ObjectKey(value(a[1])), a[2] == "1"); return "None"; }
    if (op == "del") {
        if (!d.erase(ObjectKey(value(a[1])))) throw KeyError(value(a[1]).repr().utf8());
        return "None";
    }
    if (op == "setdefault") return d.setdefault(ObjectKey(value(a[1])), value(a[2])).repr().utf8();
    if (op == "eq") return d == ordered_of(a[1]) ? "True" : "False";
    if (op == "len") return std::to_string(d.size());
    if (op == "keys") return list(d.keys()).repr().utf8();
    if (op == "items") return list(d.items()).repr().utf8();
    throw std::runtime_error("bad OrderedDict op " + op);
}

std::string run_default(defaultdict<List>& d, const std::vector<std::string>& a) {
    const std::string& op = a[0];
    if (op == "append") { d[ObjectKey(value(a[1]))].append(value(a[2])); return "None"; }
    if (op == "get") return d[ObjectKey(value(a[1]))].repr().utf8();
    if (op == "getdefault") return d.get(ObjectKey(value(a[1]))).repr().utf8();
    if (op == "pop") return d.pop(ObjectKey(value(a[1]))).repr().utf8();
    if (op == "contains") return d.contains(ObjectKey(value(a[1]))) ? "True" : "False";
    if (op == "len") return std::to_string(d.size());
    throw std::runtime_error("bad defaultdict op " + op);
}

} // namespace

int main() {
    std::string kind;
    deque dq;
    Counter counter;
    OrderedDict ordered;
    defaultdict<List> groups;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::vector<std::string> args;
        std::istringstream in(line);
        for (std::string t; in >> t;) args.push_back(t);
        if (args.empty()) continue;
        if (args[0] == "new") {
            kind = args[1];
            if (kind == "deque") {
                dq = args.size() > 2 ? deque({}, static_cast<std::size_t>(num(args[2]))) : deque();
            }
            counter = Counter();
            ordered = OrderedDict();
            groups = defaultdict<List>();
            std::cout << "new\n";
            continue;
        }
        std::string result;
        std::string state;
        try {
            if (kind == "deque") {
                result = run_deque(dq, args);
                state = dq.repr().utf8();
            } else if (kind == "counter") {
                result = run_counter(counter, args);
                state = counter.repr().utf8();
            } else if (kind == "ordereddict") {
                result = run_ordered(ordered, args);
                state = ordered.repr().utf8();
            } else {
                result = run_default(groups, args);
                state = groups.repr().utf8();
            }
            std::cout << result << " | " << state << "\n";
        } catch (const KeyError& e) {
            std::cout << "!! KeyError: " << e.what() << "\n";
        } catch (const IndexError& e) {
            std::cout << "!! IndexError: " << e.what() << "\n";
        } catch (const ValueError& e) {
            std::cout << "!! ValueError: " << e.what() << "\n";
        } catch (const TypeError& e) {
            std::cout << "!! TypeError: " << e.what() << "\n";
        } catch (const RuntimeError& e) {
            std::cout << "!! RuntimeError: " << e.what() << "\n";
        } catch (const BaseException& e) {
            std::cout << "!! Exception: " << e.what() << "\n";
        }
    }
    return 0;
}
