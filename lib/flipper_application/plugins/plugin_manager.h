#pragma once

#include <flipper_application/flipper_application.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Object that manages plugins for an application
 * Implements mass loading of plugins and provides access to their descriptors
 */
typedef struct PluginManager PluginManager;

typedef enum {
    PluginManagerErrorNone = 0,
    PluginManagerErrorLoaderError,
    PluginManagerErrorApplicationIdMismatch,
    PluginManagerErrorAPIVersionMismatch,
} PluginManagerError;

/**
 * @brief Allocates new PluginManager
 * @param application_id Application ID filter - only plugins with matching ID will be loaded
 * @param api_version Application API version filter - only plugins with matching API version
 * @param api_interface Application API interface - used to resolve plugins' API imports
 *  If plugin uses private application's API, use CompoundApiInterface
 * @return new PluginManager instance
 */
PluginManager* plugin_manager_alloc(
    const char* application_id,
    uint32_t api_version,
    const ElfApiInterface* api_interface);

/**
 * @brief Frees PluginManager
 * @param manager PluginManager instance
 */
void plugin_manager_free(PluginManager* manager);

/**
 * @brief Loads single plugin by full path
 * @param manager PluginManager instance
 * @param path Path to plugin
 * @return Error code, PluginManagerErrorLoaderError also for a plugin without an entry point
 */
PluginManagerError plugin_manager_load_single(PluginManager* manager, const char* path);

/**
 * @brief Loads all plugins from specified directory
 *
 * A file that cannot be loaded is skipped, so it does not cost the plugins listed after it, and
 * a plugin belonging to another application is passed over rather than reported as a failure.
 *
 * @param manager PluginManager instance
 * @param path Path to directory
 * @return PluginManagerErrorNone if the whole directory was read and every plugin of this
 *  application in it loaded. Returns PluginManagerErrorLoaderError if the directory cannot be
 *  opened, or the first error encountered while scanning. Use plugin_manager_get_count() for
 *  the number of successfully loaded plugins.
 */
PluginManagerError plugin_manager_load_all(PluginManager* manager, const char* path);

/**
 * @brief Loads all plugins from specified directory whose file name starts with a prefix
 *
 * Use this when the directory is shared with plugins of another kind. An app id mismatch is only
 * visible once the image has been mapped, relocated and its init run, all of which a file name
 * check costs nothing to avoid.
 *
 * @param manager PluginManager instance
 * @param path Path to directory
 * @param fal_prefix Prefix the file name must start with, compared case-sensitively, or NULL to
 *  consider every *.fal
 * @return As plugin_manager_load_all(), over the files whose name matches the prefix
 */
PluginManagerError plugin_manager_load_all_prefixed(
    PluginManager* manager,
    const char* path,
    const char* fal_prefix);

/**
 * @brief Returns number of loaded plugins
 * @param manager PluginManager instance
 * @return Number of loaded plugins
 */
uint32_t plugin_manager_get_count(PluginManager* manager);

/**
 * @brief Returns plugin descriptor by index
 * @param manager PluginManager instance
 * @param index Plugin index
 * @return Plugin descriptor
 */
const FlipperAppPluginDescriptor* plugin_manager_get(PluginManager* manager, uint32_t index);

/**
 * @brief Returns plugin entry point by index
 * @param manager PluginManager instance
 * @param index Plugin index
 * @return Plugin entry point, never NULL
 */
const void* plugin_manager_get_ep(PluginManager* manager, uint32_t index);

#ifdef __cplusplus
}
#endif
