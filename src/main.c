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
constexpr size_t height = width;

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

void vec3_cross(vec3 *result, const vec3 *a, const vec3 *b) {
  result->raw[0] = a->raw[1] * b->raw[2] -
                   a->raw[2] * b->raw[1];
  result->raw[1] = a->raw[2] * b->raw[0] -
                   a->raw[0] * b->raw[2];
  result->raw[2] = a->raw[0] * b->raw[1] -
                   a->raw[1] * b->raw[0];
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

typedef uint32_t pixel;
typedef pixel PixelBuffer[height][width];
void set_pixel(PixelBuffer buf, size_t x, size_t y, vec3 *colour) {
  if(x >= height || y >= height)
    return;

  constexpr double srgb2rgb_power = 1.0/2.2;
  uint8_t r = colour->col.r >= 1.0 ? 255 : colour->col.r < 0 ? 0 :
    (uint8_t)(256.0 * pow(colour->col.r, srgb2rgb_power));
  uint8_t g = colour->col.g >= 1.0 ? 255 : colour->col.g < 0 ? 0 :
    (uint8_t)(256.0 * pow(colour->col.g, srgb2rgb_power));
  uint8_t b = colour->col.b >= 1.0 ? 255 : colour->col.b < 0 ? 0 :
    (uint8_t)(256.0 * pow(colour->col.b, srgb2rgb_power));

  buf[height - y - 1][x] = 0xff000000 | (r << 16) | (g << 8)| b;
}

double distance(double x1, double y1, double x2, double y2) {
  return sqrt((x2-x1)*(x2-x1) + (y2-y1)*(y2-y1));
}

typedef struct {
  double x, y;
} vec2;

typedef struct {
  double posX, posY;
  double v_x, v_y;
  double mass, r;
  double force_x, force_y;

  vec2 *positions;
  size_t numPositions;
} Circle;

void render(PixelBuffer buf, double dt) {
  /*
  constexpr double warpSpeed = 10;
  dt *= warpSpeed;
  */

  constexpr double metres = (double)width / 20; // pixels per metre
  constexpr double k_gravity = 0.000000000066743;
  [[maybe_unused]] constexpr double v_light = 299792458.0 * metres;

  constexpr size_t circle2_pos_size = 200;
  static vec2 circle2_pos[circle2_pos_size] = {};

  static Circle circles[] = {
    {
      (double)width/2, (double)height/2,
      0.0, 0.0,
      .mass = 800'000'000'000.0, 22.4,
      0.0, 0.0,
      nullptr, 1,
    },
    {
      9*metres, 2*metres,
      -40.0*metres, 0.0,
      .mass = 400'000'000.0, 0.5,
      0.0, 0.0,
      circle2_pos, circle2_pos_size,
    },
  };

  //constexpr double a_earth = -9.81 * metres;
  //constexpr double a_sun = -274 * metres;

  vec3 defaultCol = {{0.015, 0.01, 0.02}};
  vec3 white = {{1.0, 1.0, 1.0}};
  for(int y = 0; y < height; y++)
    for(int x = 0; x < width; x++) {
      set_pixel(buf, x, y, &defaultCol);
      for(int i = 0; i < sizeof(circles)/sizeof(Circle); i++)
        if(distance(x, y, circles[i].posX, circles[i].posY) - circles[i].r <= 0.001 )
          set_pixel(buf, x, y, &white);
    }

  /*
  //constexpr double k_friction = 0; // superglue walls!
  //constexpr double k_friction = 0.2; // grippy walls
  //constexpr double k_friction = 0.88; // realistic walls
  constexpr double k_friction = 0.99; // very slippery walls
  //constexpr double k_friction = 1.0; // perfect walls

  */

  for(int i = 0; i < sizeof(circles)/sizeof(Circle); i++) {
    circles[i].v_x += circles[i].force_x / circles[i].mass * dt;
    circles[i].v_y += circles[i].force_y / circles[i].mass * dt;
    circles[i].posX += circles[i].v_x * dt;
    circles[i].posY += circles[i].v_y * dt;
    circles[i].force_x = 0;
    circles[i].force_y = 0;

    constexpr double k_friction = 1.0;
    if(width - circles[i].posX <= circles[i].r ||
       circles[i].posX <= circles[i].r) {
      circles[i].v_x *= -k_friction;
      circles[i].v_y *= k_friction;
      circles[i].posX = (width - circles[i].posX <= circles[i].r) ?
                        (width - circles[i].r) : circles[i].r;
    }
    if(height - circles[i].posY <= circles[i].r ||
       circles[i].posY <= circles[i].r) {
      circles[i].v_x *= k_friction;
      circles[i].v_y *= -k_friction;
      circles[i].posY = (width - circles[i].posY <= circles[i].r) ?
                        (width - circles[i].r) : circles[i].r;
    }

    for(int j = 0; j < sizeof(circles)/sizeof(Circle); j++) {
      if(j == i) continue;
      double r = distance(circles[i].posX, circles[i].posY,
                          circles[j].posX, circles[j].posY);
      double magnitude = k_gravity * circles[i].mass * circles[j].mass / r*r;
      circles[i].force_x += magnitude * (circles[j].posX - circles[i].posX);
      circles[i].force_y += magnitude * (circles[j].posY - circles[i].posY);
    }
  }
}

static void draw_frame(wayland_state *state, double dt) {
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

  render(*(PixelBuffer *)pool_data, dt);

  wl_surface_attach(state->surface, buffer, 0, 0);
  wl_surface_commit(state->surface);

  munmap(pool_data, shm_pool_size);
  wl_buffer_add_listener(buffer, &buffer_listener, nullptr);
}

static void xdg_surface_configure(void * data, struct xdg_surface *self,
                                  uint32_t serial) {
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
    draw_frame(&state, dt);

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

