// SDL 3.2.26 checks the global object registry several times per sprite.
// On Vita each lookup takes two mutexes and broadcasts a condition variable.
// Render calls and texture lifetimes are confined to the main thread. Cache
// successful lookups there, retaining SDL's registry as the source of truth.
#include "../third_party/SDL3-3.2.26/src/SDL_internal.h"

static void *renderer;
static void *textures[2048];

static void **slot(void *object, SDL_ObjectType type)
{
    if (type == SDL_OBJECT_TYPE_RENDERER) {
        return &renderer;
    }
    if (type == SDL_OBJECT_TYPE_TEXTURE) {
        return &textures[((uintptr_t)object >> 4) % SDL_arraysize(textures)];
    }
    return NULL;
}

bool FTL_RenderObjectValid(void *object, SDL_ObjectType type)
{
    void **entry = slot(object, type);
    if (object && entry && *entry == object) {
        return true;
    }
    bool valid = SDL_ObjectValid(object, type);
    if (entry && valid) {
        *entry = object;
    }
    return valid;
}

void FTL_SetRenderObjectValid(void *object, SDL_ObjectType type, bool valid)
{
    void **entry = slot(object, type);
    if (entry && *entry == object) {
        *entry = NULL;
    }
    SDL_SetObjectValid(object, type, valid);
}
