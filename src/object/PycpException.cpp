#include "object/PycpException.hpp"

#include "object/PycpClass.hpp"
#include "object/PycpGC.hpp"

#include <mutex>
#include <unordered_map>
#include <utility>

namespace Pycp {

namespace {

std::mutex g_exception_class_mutex;
std::unordered_map<std::string, Class*> g_exception_classes;

} // namespace

void RegisterExceptionClass(const std::string& name, Class* cls) {
	if (name.empty() || cls == nullptr) return;
	std::lock_guard<std::mutex> lock(g_exception_class_mutex);
	auto it = g_exception_classes.find(name);
	if (it != g_exception_classes.end()) {
		if (it->second == cls) return;
		if (it->second != nullptr) Decref(it->second);
		it->second = cls;
	} else {
		g_exception_classes.emplace(name, cls);
	}
	Incref(cls);
}

Class* LookupExceptionClass(const std::string& name) {
	std::lock_guard<std::mutex> lock(g_exception_class_mutex);
	auto it = g_exception_classes.find(name);
	return it == g_exception_classes.end() ? nullptr : it->second;
}

void ClearExceptionClassRegistry() {
	std::lock_guard<std::mutex> lock(g_exception_class_mutex);
	for (auto& kv : g_exception_classes) {
		if (kv.second != nullptr) Decref(kv.second);
	}
	g_exception_classes.clear();
}

Exception::Exception(const Exception& other)
	: std::runtime_error(other.what()),
	  file(other.file),
	  lineno(other.lineno),
	  show_location(other.show_location),
	  traceback(other.traceback),
	  type_chain(other.type_chain),
	  logical_type_class_(other.logical_type_class_),
	  error_name_(other.error_name_) {
	if (logical_type_class_ != nullptr) Incref(logical_type_class_);
}

Exception& Exception::operator=(const Exception& other) {
	if (this == &other) return *this;
	std::runtime_error::operator=(other);
	file = other.file;
	lineno = other.lineno;
	show_location = other.show_location;
	traceback = other.traceback;
	type_chain = other.type_chain;
	error_name_ = other.error_name_;
	set_logical_type_class(other.logical_type_class_);
	return *this;
}

Exception::Exception(Exception&& other)
	: std::runtime_error(std::move(other)),
	  file(std::move(other.file)),
	  lineno(other.lineno),
	  show_location(other.show_location),
	  traceback(std::move(other.traceback)),
	  type_chain(std::move(other.type_chain)),
	  logical_type_class_(other.logical_type_class_),
	  error_name_(std::move(other.error_name_)) {
	other.logical_type_class_ = nullptr;
}

Exception& Exception::operator=(Exception&& other) {
	if (this == &other) return *this;
	std::runtime_error::operator=(std::move(other));
	file = std::move(other.file);
	lineno = other.lineno;
	show_location = other.show_location;
	traceback = std::move(other.traceback);
	type_chain = std::move(other.type_chain);
	error_name_ = std::move(other.error_name_);
	if (logical_type_class_ != nullptr) Decref(logical_type_class_);
	logical_type_class_ = other.logical_type_class_;
	other.logical_type_class_ = nullptr;
	return *this;
}

Exception::~Exception() {
	if (logical_type_class_ != nullptr) Decref(logical_type_class_);
}

void Exception::set_logical_type_class(Class* cls) {
	if (cls == logical_type_class_) return;
	if (logical_type_class_ != nullptr) Decref(logical_type_class_);
	logical_type_class_ = cls;
	if (logical_type_class_ != nullptr) Incref(logical_type_class_);
}

} // namespace Pycp
