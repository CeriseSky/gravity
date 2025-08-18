#include <stdio.h>
#include <stdlib.h>
#include <wayland-client.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <xdg-shell.h>
#include <math.h>
#include <sys/time.h>

#define E_FATAL "[FATAL] - "

constexpr size_t width = 500;
constexpr size_t height = 500;

constexpr size_t ray_maxDepth = 3;
constexpr size_t raysPerBounce = 5;

typedef union {
  double raw[3];
  struct {
    double r;
    double g;
    double b;
  } __attribute__((packed)) col;
} vec3;

double vec3_dot(const vec3 *a, const vec3 *b) {
  double sum = 0.0;
  for(size_t i = 0; i < 3; i++)
    sum += a->raw[i] * b->raw[i];

  return sum;
}

void vec3_mul(vec3 *result, const vec3 *a, double factor) {
  for(size_t i = 0; i < 3; i++)
    result->raw[i] = a->raw[i] * factor;
}

void vec3_add(vec3 *result, const vec3 *a, const vec3 *b) {
  for(size_t i = 0; i < 3; i++)
    result->raw[i] = a->raw[i] + b->raw[i];
}

void vec3_sub(vec3 *result, const vec3 *a, const vec3 *b) {
  for(size_t i = 0; i < 3; i++)
    result->raw[i] = a->raw[i] - b->raw[i];
}

void vec3_normalise(vec3 *result, const vec3 *a) {
  double length = sqrt(vec3_dot(a, a));
  for(size_t i = 0; i < 3; i++)
    result->raw[i] = a->raw[i] / length;
}

void vec3_offset(vec3 *result, const vec3 *a, double offset) {
  for(size_t i = 0; i < 3; i++)
    result->raw[i] = a->raw[i] + offset;
}

void vec3_mul3(vec3 *result, const vec3 *a, const vec3 *b) {
  for(size_t i = 0; i < 3; i++)
    result->raw[i] = a->raw[i] * b->raw[i];
}

typedef struct {
  vec3 origin;
  vec3 direction;
} ray_t;

typedef struct {
  double brightness;
  vec3 colour;
} material_t;

typedef struct {
  vec3 origin;
  double radius;
  material_t material;
} sphere_t;

typedef struct {
  vec3 origin;
  vec3 normal;
  material_t material;
} plane_t;

// returns distance ray travelled if hit, -1.0 otherwise
double ray_sphere(const ray_t *ray, sphere_t *sphere) {
  double a = vec3_dot(&ray->direction, &ray->direction);
  double h = vec3_dot(&ray->direction, &ray->origin) -
             vec3_dot(&ray->direction, &sphere->origin);
  double c = vec3_dot(&ray->origin, &ray->origin)
             +vec3_dot(&sphere->origin, &sphere->origin)
             -2*vec3_dot(&ray->origin, &sphere->origin)
             -sphere->radius*sphere->radius;

  double discriminant = h*h - a*c;
  if(discriminant < 0)
    return -1.0;
  return (-h - sqrt(discriminant))/a;
}

double ray_plane(const ray_t *ray, plane_t *plane) {
  if(vec3_dot(&ray->direction, &plane->normal) > 0)
    return -1.0;

  double d = vec3_dot(&plane->normal, &plane->origin);
  return (d - vec3_dot(&ray->origin, &plane->normal))/
         vec3_dot(&ray->direction, &plane->normal);
}

sphere_t spheres[] = {
  {
    .origin = {{3.0, 0.0, -4.0}},
    .radius = 1.0,
    .material = {
      .colour = {{1.0, 1.0, 1.0}},
    },
  },
  {
    .origin = {{-3.0, 0.0, -4.0}},
    .radius = 1.0,
    .material = {
      .colour = {{1.0, 0.0, 0.0}},
    }
  },
  {
    .origin = {{0.0, 2.0, -4.0}},
    .radius = 1.3,
    .material = {
      .colour = {{1.0, 1.0, 1.0}},
      .brightness = 0.1,
    },
  },
};
constexpr size_t numSpheres = sizeof(spheres) / sizeof(sphere_t);

plane_t planes[] = {
  {
    .origin = {{0.0, -5.0, 0.0}},
    .normal = {{0.0, 1.0, 0.0}},
    .material = {
      .colour = {{1.0, 1.0, 1.0}},
    }
  },
  {
    .origin = {{0.0, 0.0, -10.0}},
    .normal = {{0.0, 0.0, 1.0}},
    .material = {
      .colour = {{1.0, 1.0, 1.0}},
    }
  },
  {
    .origin = {{-5.0, 0.0, 0.0}},
    .normal = {{1.0, 0.0, 0.0}},
    .material = {
      .colour = {{0.625, 0.1875, 0.1875}},
    }
  },
  {
    .origin = {{5.0, 0.0, 0.0}},
    .normal = {{-1.0, 0.0, 0.0}},
    .material = {
      .colour = {{0.1875, 0.625, 0.1875}},
    }
  },
  {
    .origin = {{0.0, 5.0, 0.0}},
    .normal = {{0.0, -1.0, 0.0}},
    .material = {
      .colour = {{1.0, 1.0, 1.0}},
    },
  },
  {
    .origin = {{0.0, 0.0, 5.0}},
    .normal = {{0.0, 0.0, 1.0}},
    .material = {
      .colour = {{1.0, 1.0, 1.0}},
    }
  }
};
constexpr size_t numPlanes = sizeof(planes) / sizeof(plane_t);

typedef enum {
  T_SPHERE,
  T_PLANE,
} object_type;

// returns -1.0 if the ray didn't hit anything
double ray_hit(const ray_t *ray, vec3 *normalOut, vec3 *xOut,
               material_t **materialOut) {
  double t = -1.0;
  size_t closest_index;
  object_type closest_type;
  for(size_t i = 0; i < numSpheres; i++) {
    double t_i = ray_sphere(ray, &spheres[i]);
    if((t_i < t || t < 0) && t_i >= 0) {
      t = t_i;
      closest_index = i;
      closest_type = T_SPHERE;
    }
  }

  for(size_t i = 0; i < numPlanes; i++) {
    double t_i = ray_plane(ray, &planes[i]);
    if((t_i < t || t < 0) && t_i >= 0) {
      t = t_i;
      closest_index = i;
      closest_type = T_PLANE;
    }
  }

  if(t < 0.0)
    return -1.0;

  vec3_mul(xOut, &ray->direction, t);
  vec3_add(xOut, xOut, &ray->origin);

  switch(closest_type) {
    case T_SPHERE:
      vec3_sub(normalOut, xOut, &spheres[closest_index].origin);
      vec3_normalise(normalOut, normalOut);
      *materialOut = &spheres[closest_index].material;
      break;
    case T_PLANE:
      memcpy(normalOut, &planes[closest_index].normal, sizeof(vec3));
      *materialOut = &planes[closest_index].material;
      break;
    default:
      return -1.0;
  }

  return t;
}

// returns 0.0 <= x < 1.0
double frand() {
  static double seed = 0.523;
  seed = sin(seed) * 43758.5453;
  return fmod(seed, 1.0);
}

void illuminate(vec3 *restrict output, const vec3 *x,
                const vec3 *normal, size_t depth) {
  //static vec3 lightColour = {{1.0, 1.0, 1.0}};
  memset(output, 0, sizeof(vec3));

  if(depth == 0)
    return;

  ray_t ray = {};
  memcpy(&ray.origin, x, sizeof(vec3));

  vec3 p, n;
  material_t *material;
  for(size_t i = 0; i < raysPerBounce; i++) {
    ray_t new_ray;
    memcpy(&new_ray, &ray, sizeof(ray_t));

    new_ray.direction.raw[0] = (frand() - 0.5) * 2;
    new_ray.direction.raw[1] = (frand() - 0.5) * 2;
    new_ray.direction.raw[2] = (frand() - 0.5) * 2;

    double t = ray_hit(&new_ray, &n, &p, &material);
    if(t >= 0) {
      if(material->brightness > 0) {
        memset(output, 0, sizeof(vec3));
        vec3_offset(output, output, material->brightness);
        vec3_mul3(output, output, &material->colour);
        return;
      }

      vec3 contribution;
      illuminate(&contribution, &p, &n, depth - 1);

      vec3_offset(&contribution, &contribution, material->brightness);
      vec3_mul3(&contribution, &material->colour, &contribution);

      vec3_add(output, output, &contribution);
    }
  }

}

// output is the colour of the pixel where each component
// is 0.0 for no activation, and 1.0 for full brightness
void render(size_t x, size_t y, vec3 *output) {
  int offsetX = 2 * (x - width/2);
  int offsetY = 2 * (y - height/2);

  // like a "radius" of the view plane
  // (i.e. the distance from the centre the the middle of an edge)
  constexpr double fov = M_PI/2.0;

  constexpr double viewportHeight = 0.5;
  constexpr double viewportWidth = viewportHeight *
    (double)width/(double)height;

  double cameraZ = viewportWidth / tan(fov/2);

  constexpr double pixelSizeX = 1.0 / (double)width * viewportWidth;
  constexpr double pixelSizeY = 1.0 / (double)height * viewportHeight;

  ray_t ray = {};
  ray.origin.raw[0] = (double)offsetX * pixelSizeX;
  ray.origin.raw[1] = (double)offsetY * pixelSizeY;

  memcpy(&ray.direction, &ray.origin, sizeof(vec3));
  ray.direction.raw[2] -= cameraZ;

  vec3 n, p;
  material_t *material;
  memset(output, 0, sizeof(vec3));
  for(size_t i = 0; i < raysPerBounce; i++) {
    ray_t new_ray;
    memcpy(&new_ray, &ray, sizeof(ray_t));

    new_ray.direction.raw[0] += pixelSizeX + (i * pixelSizeX / (double)raysPerBounce);
    new_ray.direction.raw[1] += pixelSizeY + (i * pixelSizeY / (double)raysPerBounce);
    vec3_normalise(&new_ray.direction, &new_ray.direction);

    double t = ray_hit(&new_ray, &n, &p, &material);
    if(t >= 0) {
      vec3 contribution;
      illuminate(&contribution, &p, &n, ray_maxDepth);
      vec3_add(output, output, &contribution);
    }
  }
}

double get_dt(void) {
  static bool firstCall = true;
  static size_t lastTime = 0;

  struct timeval timeofday;
  gettimeofday(&timeofday, nullptr);
  constexpr size_t microsecondsPerSecond = 1'000'000;
  size_t thisTime = timeofday.tv_sec*microsecondsPerSecond + timeofday.tv_usec;
  double dt = (double)(thisTime - lastTime) / (double)microsecondsPerSecond;
  lastTime = thisTime;

  if(firstCall) {
    firstCall = false;
    return 0.0;
  }

  return dt;
}

static void randname(char *buffer, size_t length) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  long r = ts.tv_nsec;
  for(int i = 0; i < length; i++) {
    buffer[i] = 'A' + ((r&15)+(r&16)*2)%26;
    r -= 15; // bad?
  }
}

static int create_shm_file(void) {
  int retries = 10;
  do {
    char name[] = "/wl_shm-XXXXXXXXX";
    randname(&name[8], 9);
    retries--;
    int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if(fd >= 0) {
      shm_unlink(name);
      return fd;
    }
  } while(retries > 0 && errno == EEXIST);
  return -1;
}

static int allocate_shm_file(size_t size) {
  int fd = create_shm_file();
  if(fd < 0)
    return -1;

  int ret;
  do {
    ret = ftruncate(fd, size);
  } while(ret < 0 && errno == EINTR);

  if(ret < 0) {
    close(fd);
    return -1;
  }
  return fd;
}


typedef struct {
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct xdg_wm_base *xdg_base;

  struct wl_surface *surface;
  struct xdg_surface *xdg_surface;
  struct xdg_toplevel *toplevel;

  bool running;
} wayland_state;

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *interface,
                            uint32_t version) {
  wayland_state *state = data;
  if(!strcmp(interface, wl_compositor_interface.name)) {
    state->compositor = wl_registry_bind(registry, name,
                                         &wl_compositor_interface, 1);
    return;
  }
  if(!strcmp(interface, wl_shm_interface.name)) {
    state->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    return;
  }
  if(!strcmp(interface, xdg_wm_base_interface.name)) {
    state->xdg_base = wl_registry_bind(registry, name,
                                       &xdg_wm_base_interface, 1);
    return;
  }

  fprintf(stderr, "registry.global: Name %u, interface '%s'\n", name,
          interface);
}
static void registry_global_remove(void *, struct wl_registry *,
                                   uint32_t name) {
  fprintf(stderr, "registry.global_remove: called for name %u\n", name);
}
static const struct wl_registry_listener registry_listener = {
  .global = registry_global,
  .global_remove = registry_global_remove,
};

static void buffer_release(void *, struct wl_buffer *buffer) {
  wl_buffer_destroy(buffer);
}
static const struct wl_buffer_listener buffer_listener = {
  .release = buffer_release,
};

static void draw_frame(wayland_state *state) {
  typedef uint32_t pixel;
  constexpr size_t shm_pool_size = width * height * sizeof(pixel);

  int shm_fd = allocate_shm_file(shm_pool_size);
  pixel *pool_data = mmap(NULL, shm_pool_size, PROT_READ | PROT_WRITE,
                          MAP_SHARED, shm_fd, 0);
  struct wl_shm_pool *pool = wl_shm_create_pool(state->shm, shm_fd,
                                                shm_pool_size);

  struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, width, height,
                                                       sizeof(pixel) * width,
                                                       WL_SHM_FORMAT_XRGB8888);
  wl_shm_pool_destroy(pool);
  close(shm_fd);

  typedef pixel PixelBuffer[height][width];
  wl_surface_attach(state->surface, buffer, 0, 0);
  for(size_t y = 0; y < height; y++)
    for(size_t x = 0; x < width; x++) {
      vec3 colour;
      render(x, y, &colour);
      constexpr double srgb2rgb_power = 1.0/2.2;
      uint8_t r = colour.col.r >= 1.0 ? 255 : colour.col.r < 0 ? 0 :
        (uint8_t)(256.0 * pow(colour.col.r, srgb2rgb_power));
      uint8_t g = colour.col.g >= 1.0 ? 255 : colour.col.g < 0 ? 0 :
        (uint8_t)(256.0 * pow(colour.col.g, srgb2rgb_power));
      uint8_t b = colour.col.b >= 1.0 ? 255 : colour.col.b < 0 ? 0 :
        (uint8_t)(256.0 * pow(colour.col.b, srgb2rgb_power));

      (*(PixelBuffer *)pool_data)[height - y - 1][x] =
        0xff000000 | (r << 16) | (g << 8) | b;
    }
  wl_surface_damage(state->surface, 0, 0, UINT32_MAX, UINT32_MAX);
  wl_surface_commit(state->surface);

  munmap(pool_data, shm_pool_size);
  wl_buffer_add_listener(buffer, &buffer_listener, nullptr);
}

static void xdg_surface_configure(void * data, struct xdg_surface *self,
                                  uint32_t serial) {
  draw_frame(data);
  xdg_surface_ack_configure(self, serial);
}
static const struct xdg_surface_listener xdg_surface_listener = {
  .configure = xdg_surface_configure,
};

static void xdg_toplevel_configure(void *, struct xdg_toplevel *,
                                   int32_t, int32_t, struct wl_array *) {}
static void xdg_toplevel_close(void *data, struct xdg_toplevel *) {
  wayland_state *state = data;
  state->running = false;
}
static const struct xdg_toplevel_listener xdg_toplevel_listener = {
  .configure = xdg_toplevel_configure,
  .close = xdg_toplevel_close,
};

static void xdg_wm_base_ping(void *data, struct xdg_wm_base *self,
                             uint32_t serial) {
  xdg_wm_base_pong(self, serial);
}
static const struct xdg_wm_base_listener xdg_wm_base_listener = {
  .ping = xdg_wm_base_ping,
};

int main() {
  struct wl_display *display = wl_display_connect(nullptr);
  if(!display) {
    fprintf(stderr, E_FATAL "Failed to connect to wayland display\n");
    return EXIT_FAILURE;
  }

  struct wl_registry *registry = wl_display_get_registry(display);
  if(!registry) {
    fprintf(stderr, E_FATAL "Failed to get wl_registry\n");
  }

  wayland_state state;
  state.running = true;
  wl_registry_add_listener(registry, &registry_listener, &state);
  wl_display_roundtrip(display);
  if(!state.compositor || !state.shm || !state.xdg_base) {
    fprintf(stderr, E_FATAL "Failed to bind to wayland globals\n");
    return EXIT_FAILURE;
  }

  xdg_wm_base_add_listener(state.xdg_base, &xdg_wm_base_listener, nullptr);

  if(!(state.surface = wl_compositor_create_surface(state.compositor))) {
    fprintf(stderr, E_FATAL "Failed to create wl_surface\n");
    return EXIT_FAILURE;
  }

  if(!(state.xdg_surface = xdg_wm_base_get_xdg_surface(state.xdg_base,
                                                       state.surface))) {
    fprintf(stderr, E_FATAL "Failed to create xdg_surface\n");
    return EXIT_FAILURE;
  }
  xdg_surface_add_listener(state.xdg_surface, &xdg_surface_listener, &state);

  if(!(state.toplevel = xdg_surface_get_toplevel(state.xdg_surface))) {
    fprintf(stderr, E_FATAL "Failed to get xdg_toplevel\n");
    return EXIT_FAILURE;
  }
  xdg_toplevel_add_listener(state.toplevel, &xdg_toplevel_listener, &state);
  xdg_toplevel_set_title(state.toplevel, "Ray tracing\n");
  xdg_toplevel_set_min_size(state.toplevel, width, height);
  xdg_toplevel_set_max_size(state.toplevel, width, height);

  // initialise first time point to be this moment
  double dt = get_dt();

  double pollTime = 0.0, pollTimeLimit = 2.0;
  size_t numFrames = 0;
  while(wl_display_roundtrip(display) != -1 &&
        state.running) {
    draw_frame(&state);

    pollTime += dt;
    if(pollTime >= pollTimeLimit) {
      fprintf(stderr, "Avg. Frametime: %.2fms (%.0ffps)\n",
              1000.0 * pollTime/(double)numFrames, (double)numFrames/pollTime);
      pollTime -= pollTimeLimit;
      numFrames = 0.0;
    }
    numFrames++;
    dt = get_dt();
  }

  wl_surface_destroy(state.surface);
  wl_compositor_destroy(state.compositor);
  wl_registry_destroy(registry);
  wl_display_disconnect(display);
  return EXIT_SUCCESS;
}

