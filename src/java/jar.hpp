// java/jar.hpp -- finding the Java that runs the front end.
#pragma once

#include <filesystem>
#include <optional>

namespace cb::java::jar {

// What the caller hands in (empty = not set).
struct Settings {
    std::filesystem::path java;           // settings.json `java`: a java executable to prefer (find_java; the translator's front end needs a JDK)
};

// Locate a `java` executable. Order: `explicit_java`, settings.java, $JAVA_HOME/bin/java.exe, PATH. A candidate
// counts only if the file exists. nullopt when there is none.
std::optional<std::filesystem::path> find_java(const Settings& settings,
                                               const std::optional<std::filesystem::path>& explicit_java = std::nullopt);

}  // namespace cb::java::jar
