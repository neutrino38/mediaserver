#ifndef CONFIGFILE_H
#define CONFIGFILE_H

#include <cstdint>
#include <set>
#include <string>
#include <vector>
#include <toml++/toml.hpp>

/**
 * The TOML reader shared by the configuration of both binaries
 * (docs/conception/CONFIG-TOML/SPEC.md §5). Every message names the file, the
 * line and the column: "<file>:<line>:<column>: <message>".
 */
struct ConfigError
{
	std::string message;
};

class ConfigSection
{
public:
	ConfigSection(const std::string& file, const toml::table& table, const std::string& path, const toml::source_region& where);

	bool Has(const char* key) const;

	// A missing key leaves `out` untouched: it already holds the default.
	void Int(const char* key, int& out, int min, int max);
	void Bool(const char* key, bool& out);
	void String(const char* key, std::string& out, bool allowEmpty = true);
	void StringList(const char* key, std::vector<std::string>& out, size_t maxCount = SIZE_MAX);

	// A missing sub-table reads as an empty one.
	ConfigSection Section(const char* key);

	// An array of tables ([[key]] blocks); a missing one reads as empty.
	std::vector<ConfigSection> Tables(const char* key);

	// Throws at the position of `key`, or of the section when the key is absent.
	[[noreturn]] void Fail(const char* key, const std::string& message) const;

	// Throws on the first key no reader asked for.
	void RejectUnknown() const;

	std::string Name(const char* key) const;

private:
	const toml::node* Node(const char* key);

	std::string			file;
	const toml::table*		table;
	std::string			path;
	toml::source_region		where;
	std::set<std::string>		known;
};

class ConfigFile
{
public:
	// Throws ConfigError on a TOML syntax error. `file` only names the source.
	ConfigFile(const std::string& file, const std::string& text);

	ConfigSection Root() const;

	static bool ReadText(const std::string& path, std::string& text, std::string& error);

private:
	std::string	file;
	toml::table	table;
};

#endif
