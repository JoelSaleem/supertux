//  SuperTux
//  Copyright (C) 2006 Matthias Braun <matze@braunis.de>
//	Updated by GiBy 2013 for SDL3 <giby_the_kid@yahoo.fr>
//
//  This program is free software: you can redistribute it and/or modify
//  it under the terms of the GNU General Public License as published by
//  the Free Software Foundation, either version 3 of the License, or
//  (at your option) any later version.
//
//  This program is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program.  If not, see <http://www.gnu.org/licenses/>.

#include "video/sdl/sdl_screen_renderer.hpp"

#include <SDL3/SDL_render.h>

#include <algorithm>
#include <sstream>

#include "math/rect.hpp"
#include "supertux/gameconfig.hpp"
#include "supertux/globals.hpp"
#include "util/log.hpp"
#include "video/sdl/sdl_painter.hpp"
#include "video/sdl/sdl_texture.hpp"
#include "video/sdl/sdl_video_system.hpp"

// The scene render scale comes from g_config->render_scale (Video options
// menu, Android default 0.25). On Android (weak GPUs, and software GLES
// in emulators) rendering at full window resolution is fill-rate bound;
// rendering into a smaller target and upscaling on present trades
// sharpness for frame rate. Measured on the emulator in
// "Welcome to Antarctica": 1.0x averaged ~25 fps, 0.5x ~33 fps,
// 0.33x ~43 fps, 0.25x ~48 fps. Tuned against emulator frame rates
// only; not validated on real hardware.

SDLScreenRenderer::SDLScreenRenderer(SDLVideoSystem& video_system, SDL_Renderer* renderer) :
  m_video_system(video_system),
  m_renderer(renderer),
  m_painter(m_video_system, *this, m_renderer)
{
  auto renderer_name = SDL_GetRendererName(m_renderer);
  if (renderer_name == nullptr)
  {
    log_warning << "Couldn't get RendererInfo: " << SDL_GetError() << std::endl;
    SDL_ClearError();
  }
  else
  {
    log_info << "SDL_Renderer: " << renderer_name << std::endl;
    log_info << "SDL_RendererFlags: " << std::endl;
    
    // TODO: Query information !!!
  
    // if (info.flags & SDL_RENDERER_SOFTWARE) { log_info << "  SDL_RENDERER_SOFTWARE" << std::endl; }
    // if (info.flags & SDL_RENDERER_ACCELERATED) { log_info << "  SDL_RENDERER_ACCELERATED" << std::endl; }
    // if (info.flags & SDL_RENDERER_PRESENTVSYNC) { log_info << "  SDL_RENDERER_PRESENTVSYNC" << std::endl; }
    // if (info.flags & SDL_RENDERER_TARGETTEXTURE) { log_info << "  SDL_RENDERER_TARGETTEXTURE" << std::endl; }
    // log_info << "Texture Formats: " << std::endl;
    // for (size_t i = 0; i < info.num_texture_formats; ++i)
    // {
    //   log_info << "  " << SDL_GetPixelFormatName(info.texture_formats[i]) << std::endl;
    // }
    // log_info << "Max Texture Width: " << info.max_texture_width << std::endl;
    // log_info << "Max Texture Height: " << info.max_texture_height << std::endl;
  }
}

SDLScreenRenderer::~SDLScreenRenderer()
{
}

void
SDLScreenRenderer::start_draw()
{
  const Rect& viewport = m_video_system.get_viewport().get_rect();
  const Vector& scale = m_video_system.get_viewport().get_scale();

  // Read live so the Video menu option takes effect without a restart.
  // Clamp defensively: a zero or out-of-range value in the config file
  // must never produce a zero-sized or oversized render target.
  const float render_scale = std::clamp(g_config->render_scale, 0.1f, 1.0f);

  SDL_Texture* target = nullptr;
  if (render_scale < 1.0f)
  {
    int out_w = 0;
    int out_h = 0;
    if (SDL_GetCurrentRenderOutputSize(m_renderer, &out_w, &out_h) &&
        out_w > 0 && out_h > 0)
    {
      m_output_size = Size(out_w, out_h);
      const Size target_size(std::max(1, static_cast<int>(out_w * render_scale)),
                             std::max(1, static_cast<int>(out_h * render_scale)));
      if (!m_render_target || m_render_target_size != target_size)
      {
        SDL_Texture* sdl_texture = SDL_CreateTexture(m_renderer,
                                                     SDL_PIXELFORMAT_RGBA8888,
                                                     SDL_TEXTUREACCESS_TARGET,
                                                     target_size.width,
                                                     target_size.height);
        if (!sdl_texture)
        {
          std::stringstream msg;
          msg << "Couldn't create render target texture: " << SDL_GetError();
          SDL_ClearError();
          throw std::runtime_error(msg.str());
        }
        SDL_SetTextureScaleMode(sdl_texture, SDL_SCALEMODE_LINEAR);
        m_render_target = TexturePtr(new SDLTexture(sdl_texture,
                                                    target_size.width,
                                                    target_size.height,
                                                    Sampler()));
        m_render_target_size = target_size;
      }
      target = static_cast<SDLTexture*>(m_render_target.get())->get_texture();
    }
  }

  if (target)
  {
    SDL_SetRenderTarget(m_renderer, target);
    // Clear the whole target first: outside the viewport the texture would
    // otherwise keep stale pixels from previous frames.
    SDL_SetRenderViewport(m_renderer, nullptr);
    SDL_SetRenderScale(m_renderer, 1.0f, 1.0f);
    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 255);
    SDL_RenderClear(m_renderer);

    // The viewport rect is in pre-scale coordinates: SDL multiplies it by
    // the render scale to get the pixel viewport. Keep it in logical
    // coordinates (divide by the unscaled viewport scale) so the pixel
    // viewport covers the whole render target; scaling the rect itself
    // down would clip the scene to the render-scale fraction of the target.
    SDL_Rect sdl_viewport = viewport.to_sdl();
    sdl_viewport.x = static_cast<int>(sdl_viewport.x / scale.x);
    sdl_viewport.y = static_cast<int>(sdl_viewport.y / scale.y);
    sdl_viewport.w = static_cast<int>(sdl_viewport.w / scale.x);
    sdl_viewport.h = static_cast<int>(sdl_viewport.h / scale.y);
    SDL_SetRenderViewport(m_renderer, &sdl_viewport);
    SDL_SetRenderScale(m_renderer, scale.x * render_scale, scale.y * render_scale);
  }
  else
  {
    SDL_Rect sdl_viewport = viewport.to_sdl();

    // SetViewport() works in scaled screen coordinates, so we have to
    // reset it to 1.0, 1.0 to get meaningful results
    SDL_SetRenderScale(m_renderer, 1.0f, 1.0f);
    SDL_SetRenderViewport(m_renderer, &sdl_viewport);
    SDL_SetRenderScale(m_renderer, scale.x, scale.y);

    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 255);
    SDL_RenderClear(m_renderer);
  }
}

void
SDLScreenRenderer::end_draw()
{
}

Rect
SDLScreenRenderer::get_rect() const
{
  return m_video_system.get_viewport().get_rect();
}

Size
SDLScreenRenderer::get_logical_size() const
{
  return m_video_system.get_viewport().get_screen_size();
}

void
SDLScreenRenderer::flip()
{
  if (m_render_target)
  {
    SDL_Texture* target = static_cast<SDLTexture*>(m_render_target.get())->get_texture();
    SDL_SetRenderTarget(m_renderer, nullptr);
    SDL_SetRenderViewport(m_renderer, nullptr);
    SDL_SetRenderScale(m_renderer, 1.0f, 1.0f);
    const SDL_FRect dstrect{0.0f, 0.0f,
                            static_cast<float>(m_output_size.width),
                            static_cast<float>(m_output_size.height)};
    SDL_RenderTexture(m_renderer, target, nullptr, &dstrect);
  }
  SDL_RenderPresent(m_renderer);
}
