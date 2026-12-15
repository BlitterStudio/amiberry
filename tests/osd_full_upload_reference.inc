// Test-only reference frozen from the original render_osd GL upload and draw.
// Each call fully uploads the source; no candidate bounds/cache logic is used.
// The caller owns a separate reference texture, configured with GL_NEAREST.
static void osd_full_upload_reference(SDL_Surface* surface, GLuint texture,
	const GLOverlayState& overlay, int x, int y, int w, int h)
{
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texture);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, surface->pitch / 4);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, surface->w, surface->h, 0,
		GL_RGBA, GL_UNSIGNED_BYTE, surface->pixels);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);

	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDisable(GL_SCISSOR_TEST);
	glViewport(x, y, w, h);
	glUseProgram(overlay.osd_program);
	if (overlay.osd_tex_loc != -1) glUniform1i(overlay.osd_tex_loc, 0);
	glBindVertexArray(overlay.osd_vao);
	glEnableVertexAttribArray(0);
	glDisableVertexAttribArray(1);
	glDisableVertexAttribArray(2);

	float osd_w = (float)surface->w;
	float osd_h = (float)surface->h;
	float win_w = (float)w;
	float win_h = (float)h;
	float scale_x = win_w / osd_w;
	float scaled_h = osd_h * scale_x;
	float ndc_h = (scaled_h / win_h) * 2.0f;
	float x0 = -1.0f;
	float x1 = 1.0f;
	float y0 = -1.0f;
	float y1 = y0 + ndc_h;
	GLfloat vertices[] = {
		x0, y0, 0.0f, 1.0f,
		x1, y0, 1.0f, 1.0f,
		x1, y1, 1.0f, 0.0f,
		x0, y1, 0.0f, 0.0f,
	};
	glBindBuffer(GL_ARRAY_BUFFER, overlay.osd_vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), 0);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
	glDisableVertexAttribArray(0);
	glDisableVertexAttribArray(1);
	glDisableVertexAttribArray(2);
	glDisableVertexAttribArray(2);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindVertexArray(0);
	glDisable(GL_BLEND);
	glUseProgram(0);
}
