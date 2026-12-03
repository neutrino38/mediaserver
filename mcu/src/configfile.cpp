#include "configfile.h"

#include <cerrno>
#include <cstring>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace
{

std::string At(const std::string& file, const toml::source_region& where)
{
	if (!where.begin.line)
		return file + ": ";
	return file + ":" + std::to_string(where.begin.line) + ":" + std::to_string(where.begin.column) + ": ";
}

const toml::table& EmptyTable()
{
	static const toml::table empty;
	return empty;
}

}

ConfigSection::ConfigSection(const std::string& file, const toml::table& table, const std::string& path, const toml::source_region& where) :
	file(file),
	table(&table),
	path(path),
	where(where)
{
}

std::string ConfigSection::Name(const char* key) const
{
	return path.empty() ? key : path + "." + key;
}

bool ConfigSection::Has(const char* key) const
{
	return table->contains(key);
}

const toml::node* ConfigSection::Node(const char* key)
{
	known.insert(key);
	return table->get(key);
}

void ConfigSection::Fail(const char* key, const std::string& message) const
{
	const toml::node* node = table->get(key);
	throw ConfigError{At(file, node ? node->source() : where) + message};
}

void ConfigSection::Int(const char* key, int& out, int min, int max)
{
	const toml::node* node = Node(key);
	if (!node)
		return;
	const toml::value<int64_t>* value = node->as_integer();
	if (!value || value->get() < min || value->get() > max)
		Fail(key, "'" + Name(key) + "' must be an integer from " + std::to_string(min) + " to " + std::to_string(max));
	out = (int)value->get();
}

void ConfigSection::Bool(const char* key, bool& out)
{
	const toml::node* node = Node(key);
	if (!node)
		return;
	if (!node->is_boolean())
		Fail(key, "'" + Name(key) + "' must be true or false");
	out = node->as_boolean()->get();
}

void ConfigSection::String(const char* key, std::string& out, bool allowEmpty)
{
	const toml::node* node = Node(key);
	if (!node)
		return;
	if (!node->is_string() || (!allowEmpty && node->as_string()->get().empty()))
		Fail(key, "'" + Name(key) + "' must be a" + (allowEmpty ? "" : " non-empty") + " string");
	out = node->as_string()->get();
}

void ConfigSection::StringList(const char* key, std::vector<std::string>& out, size_t maxCount)
{
	const toml::node* node = Node(key);
	if (!node)
		return;
	const toml::array* array = node->as_array();
	const std::string expected = "'" + Name(key) + "' must be an array of "
		+ (maxCount == SIZE_MAX ? std::string() : "at most " + std::to_string(maxCount) + " ") + "non-empty strings";
	if (!array || array->size() > maxCount)
		Fail(key, expected);
	std::vector<std::string> values;
	for (const toml::node& item : *array)
	{
		if (!item.is_string() || item.as_string()->get().empty())
			throw ConfigError{At(file, item.source()) + expected};
		values.push_back(item.as_string()->get());
	}
	out = values;
}

ConfigSection ConfigSection::Section(const char* key)
{
	const toml::node* node = Node(key);
	if (!node)
		return ConfigSection(file, EmptyTable(), Name(key), where);
	if (!node->is_table())
		Fail(key, "'" + Name(key) + "' must be a section");
	return ConfigSection(file, *node->as_table(), Name(key), node->source());
}

std::vector<ConfigSection> ConfigSection::Tables(const char* key)
{
	std::vector<ConfigSection> tables;
	const toml::node* node = Node(key);
	if (!node)
		return tables;
	const toml::array* array = node->as_array();
	if (!array || (!array->empty() && !array->is_array_of_tables()))
		Fail(key, "'" + Name(key) + "' must be an array of tables, one [[" + Name(key) + "]] block each");
	for (const toml::node& item : *array)
		tables.emplace_back(file, *item.as_table(), Name(key), item.source());
	return tables;
}

void ConfigSection::RejectUnknown() const
{
	for (auto&& [key, value] : *table)
	{
		const std::string name(key.str());
		if (known.count(name))
			continue;
		const toml::source_region& at = key.source().begin.line ? key.source() : value.source();
		throw ConfigError{At(file, at) + "unknown " + (value.is_table() ? "section" : "key") + " '" + Name(name.c_str()) + "'"};
	}
}

ConfigFile::ConfigFile(const std::string& file, const std::string& text) :
	file(file)
{
	try
	{
		table = toml::parse(text, file);
	}
	catch (const toml::parse_error& e)
	{
		throw ConfigError{At(file, e.source()) + std::string(e.description())};
	}
}

ConfigSection ConfigFile::Root() const
{
	return ConfigSection(file, table, "", toml::source_region{});
}

bool ConfigFile::ReadText(const std::string& path, std::string& text, std::string& error)
{
	// An ifstream opens a directory, which would read as an empty, valid file.
	struct stat st;
	if (stat(path.c_str(), &st) == 0 && !S_ISREG(st.st_mode))
	{
		error = path + ": cannot read the configuration: not a regular file";
		return false;
	}
	std::ifstream in(path, std::ios::binary);
	if (!in)
	{
		error = path + ": cannot read the configuration: " + strerror(errno);
		return false;
	}
	std::ostringstream content;
	content << in.rdbuf();
	if (in.bad())
	{
		error = path + ": cannot read the configuration: " + strerror(errno);
		return false;
	}
	text = content.str();
	return true;
}
